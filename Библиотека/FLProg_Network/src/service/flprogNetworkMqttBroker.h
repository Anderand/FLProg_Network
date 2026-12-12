/*
 * FLProg_Network dev.27 — route-aware MQTT 3.1.1 QoS 0/1/2 broker service.
 *
 * Include this header only in projects which instantiate this service. It is
 * serviced by FLProgNetworkInterface::pool(); it never opens a platform socket
 * directly. The broker engine uses the portable managed TCP server transport.
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "../flprogNetworkProfile.h"

#if !FLPROG_NETWORK_AVR_LITE && \
    (defined(ESP32) || defined(ESP8266) || defined(ARDUINO_ARCH_RP2040) || \
     defined(ARDUINO_ARCH_STM32) || defined(ARDUINO_ARCH_AVR) || \
     defined(FLPROG_NETWORK_MQTT_BROKER_FORCE_SUPPORTED))
#define FLPROG_NETWORK_MQTT_BROKER_SUPPORTED 1
#else
#define FLPROG_NETWORK_MQTT_BROKER_SUPPORTED 0
#error "FLProg_Network MQTT broker service supports ESP32, ESP8266, RP2040, STM32, and full AVR builds only."
#endif

#include "flprogNetworkService.h"
#include "flprogNetworkMqttBrokerEngine.h"
#include "../protocol/flprogNetworkTcpServer.h"

#ifndef FLPROG_MQTT_BROKER_DEFAULT_PORT
#define FLPROG_MQTT_BROKER_DEFAULT_PORT 1883U
#endif
#ifndef FLPROG_MQTT_BROKER_MAX_CLIENTS
  #if defined(ARDUINO_ARCH_AVR)
    #define FLPROG_MQTT_BROKER_MAX_CLIENTS 2U
  #else
    #define FLPROG_MQTT_BROKER_MAX_CLIENTS 4U
  #endif
#endif
#ifndef FLPROG_MQTT_BROKER_TOPIC_CAPACITY
  #if defined(ARDUINO_ARCH_AVR)
    #define FLPROG_MQTT_BROKER_TOPIC_CAPACITY 4U
  #else
    #define FLPROG_MQTT_BROKER_TOPIC_CAPACITY 8U
  #endif
#endif
#ifndef FLPROG_MQTT_BROKER_RETAINED_CAPACITY
  #if defined(ARDUINO_ARCH_AVR)
    #define FLPROG_MQTT_BROKER_RETAINED_CAPACITY 4U
  #else
    #define FLPROG_MQTT_BROKER_RETAINED_CAPACITY 8U
  #endif
#endif
#ifndef FLPROG_MQTT_BROKER_PACKET_CAPACITY
  #if defined(ARDUINO_ARCH_AVR)
    #define FLPROG_MQTT_BROKER_PACKET_CAPACITY 64U
  #else
    #define FLPROG_MQTT_BROKER_PACKET_CAPACITY 256U
  #endif
#endif
#ifndef FLPROG_MQTT_BROKER_PUBLISH_QUEUE
#  if defined(ARDUINO_ARCH_AVR)
#    define FLPROG_MQTT_BROKER_PUBLISH_QUEUE 1U
#  else
#    define FLPROG_MQTT_BROKER_PUBLISH_QUEUE 4U
#  endif
#endif
#ifndef FLPROG_MQTT_BROKER_INFLIGHT
#  if defined(ARDUINO_ARCH_AVR)
#    define FLPROG_MQTT_BROKER_INFLIGHT 1U
#  else
#    define FLPROG_MQTT_BROKER_INFLIGHT 4U
#  endif
#endif

#define FLPROG_MQTT_BROKER_ERROR_NONE          0U
#define FLPROG_MQTT_BROKER_ERROR_CONFIG        1U
#define FLPROG_MQTT_BROKER_ERROR_SERVICE_LIMIT 2U
#define FLPROG_MQTT_BROKER_ERROR_LISTENER      3U
#define FLPROG_MQTT_BROKER_ERROR_CREDENTIALS   4U
#define FLPROG_MQTT_BROKER_ERROR_PUBLISH_QUEUE 5U

typedef void (*FLProgNetworkMqttBrokerMessageCallback)(
    const char *topic, const uint8_t *payload, size_t length, bool retained,
    void *context);
typedef void (*FLProgNetworkMqttBrokerMessageCallbackEx)(
    const char *topic, const uint8_t *payload, size_t length, uint8_t qos,
    bool retained, void *context);
typedef void (*FLProgNetworkMqttBrokerSubscribeCallback)(
    const char *topicFilter, void *context);

// Adapter for one accepted managed TCP server slot. The broker engine owns a
// copy of this small pointer wrapper; FLProgNetworkTcpServer owns the socket.
class FLProgNetworkMqttBrokerStream
{
public:
    FLProgNetworkMqttBrokerStream() : _client(nullptr) {}
    explicit FLProgNetworkMqttBrokerStream(FLProgNetworkTcpServerClient *client)
        : _client(client) {}

    bool connected() const { return _client != nullptr && _client->active(); }
    int available() { return connected() ? _client->available() : 0; }
    int read() { return connected() ? _client->read() : -1; }
    size_t write(const uint8_t *data, size_t length)
    {
        return connected() ? _client->write(data, length) : 0;
    }
    void stop()
    {
        if (connected()) _client->stop();
    }

private:
    FLProgNetworkTcpServerClient *_client;
};

class FLProgNetworkMqttBroker : public FLProgNetworkService
{
public:
    FLProgNetworkMqttBroker();
    FLProgNetworkMqttBroker(const FLProgNetworkMqttBroker &) = delete;
    FLProgNetworkMqttBroker &operator=(const FLProgNetworkMqttBroker &) = delete;
    ~FLProgNetworkMqttBroker() override;

    // Route 0 uses FLProg_Network's automatic route selection. The listener
    // starts accepting once network.pool() selects a ready transport.
    bool begin(FLProgNetworkInterface &network,
               uint16_t port = FLPROG_MQTT_BROKER_DEFAULT_PORT,
               uint8_t route = 0,
               uint8_t maxClients = FLPROG_MQTT_BROKER_MAX_CLIENTS);
    void end();
    void pool() override;

    // No credentials means anonymous access. To enable authentication provide
    // both values; empty/partial credentials are rejected.
    bool setCredentials(const char *username, const char *password);
    bool setCredentials(const String &username, const String &password)
    {
        return setCredentials(username.c_str(), password.c_str());
    }
    void clearCredentials();
    bool hasCredentials() const { return _username[0] != 0; }
    const char *username() const { return _username; }

    void setMessageCallback(FLProgNetworkMqttBrokerMessageCallback callback,
                            void *context = nullptr);
    void setMessageCallbackEx(FLProgNetworkMqttBrokerMessageCallbackEx callback,
                              void *context = nullptr);
    void setSubscribeCallback(FLProgNetworkMqttBrokerSubscribeCallback callback,
                              void *context = nullptr);

    // Queue a QoS 0 publish for a later service pool pass. Topic and payload
    // storage is copied; no socket I/O is performed by this call.
    bool publish(const char *topic, const uint8_t *payload, size_t length,
                 bool retained = false);
    // QoS 0/1/2 panel-originated PUBLISH. Per-subscriber QoS is capped by its
    // highest matching subscription QoS. Inbound mappings use publisher QoS.
    bool publishQos(const char *topic, const uint8_t *payload, size_t length,
                     uint8_t qos, bool retained = false);
    bool publish(const char *topic, const char *payload, bool retained = false);
    bool publish(const String &topic, const String &payload, bool retained = false)
    {
        return publish(topic.c_str(), payload.c_str(), retained);
    }

    bool running() const { return _running; }
    bool listening() const { return _server.listening(); }
    uint16_t port() const { return _server.port(); }
    uint8_t route() const { return _route; }
    uint8_t maxClients() const { return _maxClients; }
    uint8_t connectedClients() const { return (uint8_t)_broker.connectedClients(); }
    uint8_t error() const { return _error; }
    uint32_t acceptedClients() const { return _acceptedClients; }
    uint32_t rejectedClients() const { return _rejectedClients; }
    uint32_t publishedMessages() const { return _publishedMessages; }
    // Per-subscriber live messages refused because QoS in-flight was full.
    uint32_t liveDeliveryDrops() const { return _broker.liveDeliveryDrops(); }

private:
    struct PublishEntry
    {
        char topic[64];
        uint8_t payload[FLPROG_MQTT_BROKER_PACKET_CAPACITY];
        uint16_t length;
        uint8_t qos;
        bool retained;
        bool used;
    };

    static void onEnginePublish(void *context, const char *topic,
                                const uint8_t *payload, size_t length,
                                uint8_t qos, bool retained);
    static void onEngineSubscribe(void *context, const char *topicFilter,
                                  uint8_t qos);
    bool enqueuePublish(const char *topic, const uint8_t *payload,
                        size_t length, uint8_t qos, bool retained);
    void acceptClients();
    void servicePublishQueue();

    FLProgNetworkTcpServer _server;
    FLProgNetworkMqttBrokerEngine<FLProgNetworkMqttBrokerStream,
                                  FLPROG_MQTT_BROKER_MAX_CLIENTS,
                                  FLPROG_MQTT_BROKER_TOPIC_CAPACITY,
                                  FLPROG_MQTT_BROKER_RETAINED_CAPACITY,
                                  FLPROG_MQTT_BROKER_PACKET_CAPACITY,
                                  FLPROG_MQTT_BROKER_INFLIGHT> _broker;
    PublishEntry _publishQueue[FLPROG_MQTT_BROKER_PUBLISH_QUEUE];
    char _username[64];
    char _password[64];
    FLProgNetworkMqttBrokerMessageCallback _messageCallback;
    FLProgNetworkMqttBrokerMessageCallbackEx _messageCallbackEx;
    FLProgNetworkMqttBrokerSubscribeCallback _subscribeCallback;
    void *_messageContext;
    void *_subscribeContext;
    uint8_t _route;
    uint8_t _maxClients;
    uint16_t _port;
    uint8_t _queueHead;
    uint8_t _queueTail;
    uint8_t _queueCount;
    uint8_t _error;
    bool _running;
    uint32_t _acceptedClients;
    uint32_t _rejectedClients;
    uint32_t _publishedMessages;
};
