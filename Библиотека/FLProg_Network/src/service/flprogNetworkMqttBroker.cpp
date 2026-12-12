#include "../flprogNetworkProfile.h"
#if !FLPROG_NETWORK_AVR_LITE && \
    (defined(ESP32) || defined(ESP8266) || defined(ARDUINO_ARCH_RP2040) || \
     defined(ARDUINO_ARCH_STM32) || defined(ARDUINO_ARCH_AVR) || \
     defined(FLPROG_NETWORK_MQTT_BROKER_FORCE_SUPPORTED))

#include "flprogNetworkMqttBroker.h"
#include "../flprogNetwork.h"
#include <string.h>

FLProgNetworkMqttBroker::FLProgNetworkMqttBroker()
    : _messageCallback(nullptr), _messageCallbackEx(nullptr), _subscribeCallback(nullptr),
      _messageContext(nullptr), _subscribeContext(nullptr), _route(0),
      _maxClients(0), _queueHead(0), _queueTail(0), _queueCount(0),
      _error(FLPROG_MQTT_BROKER_ERROR_NONE), _running(false),
      _acceptedClients(0), _rejectedClients(0), _publishedMessages(0)
{
    _username[0] = 0;
    _password[0] = 0;
    memset(_publishQueue, 0, sizeof(_publishQueue));
}

FLProgNetworkMqttBroker::~FLProgNetworkMqttBroker()
{
    end();
}

bool FLProgNetworkMqttBroker::begin(
    FLProgNetworkInterface &network,
    uint16_t portValue,
    uint8_t routeValue,
    uint8_t maxClientsValue)
{
    end();
    if (portValue == 0 || maxClientsValue == 0 ||
        maxClientsValue > FLPROG_MQTT_BROKER_MAX_CLIENTS)
    {
        _error = FLPROG_MQTT_BROKER_ERROR_CONFIG;
        return false;
    }
    // If the configured active limit is below compile-time capacity, keep one
    // spare TCP slot for CONNECT takeover by an already active ClientId.
    uint8_t transportClients = maxClientsValue;
    if (transportClients < FLPROG_MQTT_BROKER_MAX_CLIENTS &&
        transportClients < FLPROG_TCP_SERVER_MAX_CLIENTS) ++transportClients;
    if (!_server.beginChild(network, portValue, routeValue, transportClients))
    {
        _error = FLPROG_MQTT_BROKER_ERROR_LISTENER;
        return false;
    }
    // MQTT Keep Alive (1.5x) is enforced per session in the broker engine.
    // Disable the shared TCP idle close so it cannot preempt that deadline.
    _server.setClientIdleTimeout(0);
    if (!attach(network))
    {
        _server.end();
        _error = FLPROG_MQTT_BROKER_ERROR_SERVICE_LIMIT;
        return false;
    }

    _route = routeValue;
    _maxClients = maxClientsValue;
    _broker.reset();
    (void)_broker.setClientLimit(maxClientsValue);
    _broker.begin(hasCredentials() ? _username : nullptr,
                  hasCredentials() ? _password : nullptr);
    _broker.onPublish(&FLProgNetworkMqttBroker::onEnginePublish, this);
    _broker.onSubscribe(&FLProgNetworkMqttBroker::onEngineSubscribe, this);
    _running = true;
    _error = FLPROG_MQTT_BROKER_ERROR_NONE;
    return true;
}

void FLProgNetworkMqttBroker::end()
{
    _running = false;
    _broker.reset();
    _server.end();
    detach();
    memset(_publishQueue, 0, sizeof(_publishQueue));
    _queueHead = _queueTail = _queueCount = 0;
    _maxClients = 0;
}

bool FLProgNetworkMqttBroker::setCredentials(
    const char *usernameValue, const char *passwordValue)
{
    if ((usernameValue == nullptr) != (passwordValue == nullptr))
    {
        _error = FLPROG_MQTT_BROKER_ERROR_CREDENTIALS;
        return false;
    }
    if (usernameValue == nullptr)
    {
        clearCredentials();
        return true;
    }
    const size_t usernameLength = strlen(usernameValue);
    const size_t passwordLength = strlen(passwordValue);
    if (usernameLength == 0 || passwordLength == 0 ||
        usernameLength >= sizeof(_username) ||
        passwordLength >= sizeof(_password))
    {
        _error = FLPROG_MQTT_BROKER_ERROR_CREDENTIALS;
        return false;
    }
    memcpy(_username, usernameValue, usernameLength + 1);
    memcpy(_password, passwordValue, passwordLength + 1);
    if (_running) _broker.begin(_username, _password);
    _error = FLPROG_MQTT_BROKER_ERROR_NONE;
    return true;
}

void FLProgNetworkMqttBroker::clearCredentials()
{
    _username[0] = 0;
    _password[0] = 0;
    if (_running) _broker.begin(nullptr, nullptr);
    _error = FLPROG_MQTT_BROKER_ERROR_NONE;
}

void FLProgNetworkMqttBroker::setMessageCallback(
    FLProgNetworkMqttBrokerMessageCallback callback, void *context)
{
    _messageCallback = callback;
    _messageCallbackEx = nullptr;
    _messageContext = context;
}

void FLProgNetworkMqttBroker::setMessageCallbackEx(
    FLProgNetworkMqttBrokerMessageCallbackEx callback, void *context)
{
    _messageCallback = nullptr;
    _messageCallbackEx = callback;
    _messageContext = context;
}

void FLProgNetworkMqttBroker::setSubscribeCallback(
    FLProgNetworkMqttBrokerSubscribeCallback callback, void *context)
{
    _subscribeCallback = callback;
    _subscribeContext = context;
}

bool FLProgNetworkMqttBroker::publish(
    const char *topic, const uint8_t *payload, size_t length, bool retained)
{
    return publishQos(topic, payload, length, 0, retained);
}

bool FLProgNetworkMqttBroker::publishQos(
    const char *topic, const uint8_t *payload, size_t length,
    uint8_t qos, bool retained)
{
    if (topic == nullptr || topic[0] == 0 || strlen(topic) >= 64 ||
        strchr(topic, '+') != nullptr || strchr(topic, '#') != nullptr ||
        (length != 0 && payload == nullptr) || qos > 2 ||
        strlen(topic) + 2U + (qos ? 2U : 0U) > FLPROG_MQTT_BROKER_PACKET_CAPACITY ||
        length > FLPROG_MQTT_BROKER_PACKET_CAPACITY - strlen(topic) - 2U - (qos ? 2U : 0U))
    {
        _error = FLPROG_MQTT_BROKER_ERROR_CONFIG;
        return false;
    }
    const size_t topicLength = strlen(topic);
    if (topicLength + length + 2U + (qos ? 2U : 0U) > FLPROG_MQTT_BROKER_PACKET_CAPACITY)
    {
        _error = FLPROG_MQTT_BROKER_ERROR_CONFIG;
        return false;
    }
    return enqueuePublish(topic, payload, length, qos, retained);
}

bool FLProgNetworkMqttBroker::publish(
    const char *topic, const char *payload, bool retained)
{
    const char *value = payload == nullptr ? "" : payload;
    return publish(topic, reinterpret_cast<const uint8_t *>(value),
                   strlen(value), retained);
}

bool FLProgNetworkMqttBroker::enqueuePublish(
    const char *topic, const uint8_t *payload, size_t length,
    uint8_t qos, bool retained)
{
    if (_queueCount >= FLPROG_MQTT_BROKER_PUBLISH_QUEUE)
    {
        _error = FLPROG_MQTT_BROKER_ERROR_PUBLISH_QUEUE;
        return false;
    }
    PublishEntry &entry = _publishQueue[_queueTail];
    const size_t topicLength = strlen(topic);
    memcpy(entry.topic, topic, topicLength + 1);
    if (length != 0) memcpy(entry.payload, payload, length);
    entry.length = (uint16_t)length;
    entry.qos = qos;
    entry.retained = retained;
    entry.used = true;
    _queueTail = (uint8_t)((_queueTail + 1U) % FLPROG_MQTT_BROKER_PUBLISH_QUEUE);
    _queueCount++;
    _error = FLPROG_MQTT_BROKER_ERROR_NONE;
    return true;
}

void FLProgNetworkMqttBroker::onEnginePublish(
    void *context, const char *topic, const uint8_t *payload,
    size_t length, uint8_t qos, bool retained)
{
    FLProgNetworkMqttBroker *self = static_cast<FLProgNetworkMqttBroker *>(context);
    if (self != nullptr && self->_messageCallbackEx != nullptr)
    {
        self->_messageCallbackEx(topic, payload, length, qos, retained,
                                 self->_messageContext);
    }
    else if (self != nullptr && self->_messageCallback != nullptr)
    {
        self->_messageCallback(topic, payload, length, retained,
                              self->_messageContext);
    }
}

void FLProgNetworkMqttBroker::onEngineSubscribe(
    void *context, const char *topicFilter, uint8_t qos)
{
    (void)qos;
    FLProgNetworkMqttBroker *self = static_cast<FLProgNetworkMqttBroker *>(context);
    if (self != nullptr && self->_subscribeCallback != nullptr)
    {
        self->_subscribeCallback(topicFilter, self->_subscribeContext);
    }
}

void FLProgNetworkMqttBroker::acceptClients()
{
    for (uint8_t work = 0; work < FLPROG_MQTT_BROKER_MAX_CLIENTS; ++work)
    {
        FLProgNetworkTcpServerClient *client = _server.takeNewClient();
        if (client == nullptr) return;
        if (_broker.addClient(FLProgNetworkMqttBrokerStream(client)))
        {
            _acceptedClients++;
        }
        else
        {
            client->stop();
            _rejectedClients++;
        }
    }
}

void FLProgNetworkMqttBroker::servicePublishQueue()
{
    // Bound work to one outbound message per network pool pass.
    if (_queueCount == 0) return;
    PublishEntry &entry = _publishQueue[_queueHead];
    if (entry.used && _broker.publish(entry.topic, entry.payload,
                                      entry.length, entry.qos, entry.retained))
    {
        _publishedMessages++;
    }
    else
    {
        _error = FLPROG_MQTT_BROKER_ERROR_PUBLISH_QUEUE;
    }
    memset(&entry, 0, sizeof(entry));
    _queueHead = (uint8_t)((_queueHead + 1U) % FLPROG_MQTT_BROKER_PUBLISH_QUEUE);
    _queueCount--;
}

void FLProgNetworkMqttBroker::pool()
{
    if (!_running || serviceNetwork() == nullptr) return;
    _server.pool();
    acceptClients();
    _broker.poll();
    servicePublishQueue();
}

#endif // !FLPROG_NETWORK_AVR_LITE
