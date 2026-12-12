// Generated from the two .ubi files by build_blocks.py.
#include <WiFi.h>
#include <flprogNetwork.h>

static const char DEMO_SSID[] = "FLProg-Blocks-S3";
static const char DEMO_PASSWORD[] = "FlprogS3Demo";
FLProgOnBoardWifiInterface demoNetwork;
static bool demoWsWelcomeSent = false;
static bool demoMqttPublishSent = false;
static bool demoWsReceived = false;
static bool demoMqttReceived = false;
static String demoWsLastText;
static String demoMqttLastTopic;
static String demoMqttLastPayload;
#include <flprogNetwork.h>
#include <string.h>
#include <service/flprogNetworkHttpServer.h>
static FLProgNetworkHttpServer flpUserWsServer;
static bool flpUserWsRouteAdded = false;
static bool flpUserWsRunning = false;
static bool flpUserWsAttempted = false;
static bool flpUserWsPrevSend = false;
static bool flpUserWsRxPending = false;
static uint32_t flpUserWsSession = 0;
static char flpUserWsRxText[129] = {};
static uint16_t flpUserWsRxLength = 0;
static uint8_t flpUserWsError = 0;
#include <flprogNetwork.h>
#include <string.h>
#include <service/flprogNetworkMqttBroker.h>
static FLProgNetworkMqttBroker flpUserMqttBroker;
static bool flpUserMqttRunning = false;
static bool flpUserMqttAttempted = false;
static bool flpUserMqttPrevSend = false;
static bool flpUserMqttRxPending = false;
static bool flpUserMqttRxRetained = false;
static uint8_t flpUserMqttRxQos = 0;
static uint8_t flpUserMqttError = 0;
static char flpUserMqttRxTopic[64] = {};
static char flpUserMqttRxPayload[129] = {};

void websocketBlockTick() {
    bool ENABLE = true;
    long NET_ID = 1;
    long PORT = 8080;
    long MAX_CLIENTS = 2;
    bool SEND = false;
    String TEXT = String("hello from WebSocket block");
    bool RUNNING = false;
    long CLIENTS = 0;
    bool RECEIVED = false;
    String RX_TEXT = String();
    bool SEND_OK = false;
    long ERR = 0;
    SEND = flpUserWsServer.listening() && flpUserWsSession != 0 && !demoWsWelcomeSent;
SEND_OK = false;
RECEIVED = false;
if (!ENABLE) {
    if (flpUserWsRunning) flpUserWsServer.end();
    flpUserWsRunning = false;
    flpUserWsAttempted = false;
    flpUserWsError = 0;
    flpUserWsSession = 0;
    flpUserWsRxPending = false;
} else if (!flpUserWsRunning && !flpUserWsAttempted) {
    FLProgNetworkInterface *flpUserWsNetwork = nullptr;
    if (NET_ID >= 0 && NET_ID < 255)
        flpUserWsNetwork = flprogNetworkDevices.getDevice((FLProgNetworkDeviceId)NET_ID);
    if (flpUserWsNetwork == nullptr) {
        flpUserWsError = 100; // Interface ID is not registered in this project.
    } else {
        flpUserWsAttempted = true;
        if (PORT < 1 || PORT > 65535 || MAX_CLIENTS < 2 ||
            MAX_CLIENTS > FLPROG_HTTP_SERVER_MAX_CLIENTS) {
            flpUserWsError = 101;
        } else {
            if (!flpUserWsRouteAdded) {
                flpUserWsRouteAdded = flpUserWsServer.addWebSocketHandler("/ws",
                    [](FLProgNetworkHttpServer *http, uint32_t sessionId, uint8_t event,
                       const uint8_t *payload, uint16_t length) {
                        if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT) {
                            flpUserWsSession = sessionId;
                        } else if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT) {
                            if (flpUserWsSession == sessionId) flpUserWsSession = 0;
                        } else if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT) {
                            if (length > sizeof(flpUserWsRxText) - 1U ||
                                (length > 0 && (payload == nullptr || memchr(payload, 0, length) != nullptr))) {
                                flpUserWsError = 102; // Text is bounded and cannot contain NUL.
                                return;
                            }
                            if (length > 0) memcpy(flpUserWsRxText, payload, length);
                            flpUserWsRxText[length] = 0;
                            flpUserWsRxLength = length;
                            flpUserWsRxPending = true;
                            flpUserWsError = 0;
                            if (!http->sendWebSocketText(sessionId,
                                    reinterpret_cast<const char *>(payload), length))
                                flpUserWsError = 103; // Echo queue refused the frame.
                        } else if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_BINARY) {
                            flpUserWsError = 104; // This variable binding accepts text only.
                        }
                    });
                if (!flpUserWsRouteAdded)
                    flpUserWsError = 105 + flpUserWsServer.registrationError();
            }
            if (flpUserWsRouteAdded) {
                flpUserWsRunning = flpUserWsServer.begin(*flpUserWsNetwork,
                    (uint16_t)PORT, 0, (uint8_t)MAX_CLIENTS);
                if (!flpUserWsRunning)
                    flpUserWsError = flpUserWsServer.error() ? flpUserWsServer.error() : 106;
                else flpUserWsError = 0;
            }
        }
    }
}
RUNNING = flpUserWsRunning && flpUserWsServer.listening();
CLIENTS = (long)flpUserWsServer.clientCount();
if (flpUserWsRxPending) {
    RECEIVED = true;
    RX_TEXT = String(flpUserWsRxText);
    flpUserWsRxPending = false;
}
if (SEND && !flpUserWsPrevSend) {
    if (RUNNING && flpUserWsSession != 0 &&
        TEXT.length() <= FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES &&
        (TEXT.length() == 0 || memchr(TEXT.c_str(), 0, TEXT.length()) == nullptr)) {
        SEND_OK = flpUserWsServer.sendWebSocketText(flpUserWsSession,
            TEXT.c_str(), (uint16_t)TEXT.length());
        if (!SEND_OK) flpUserWsError = 107;
        else flpUserWsError = 0;
    } else flpUserWsError = 109;
}
flpUserWsPrevSend = SEND;
ERR = (long)flpUserWsError;
    if (SEND_OK) demoWsWelcomeSent = true;
    if (RECEIVED) { demoWsReceived = true; demoWsLastText = RX_TEXT; }
}

void mqttBrokerBlockTick() {
    bool ENABLE = true;
    long NET_ID = 1;
    long PORT = 1883;
    long MAX_CLIENTS = 4;
    String USER = String("demo");
    String PASSWORD = String("demo-only-29");
    bool SEND = false;
    String TOPIC = String("demo/panel/s3");
    String PAYLOAD = String("hello from local broker");
    long QOS = 1;
    bool RETAIN = true;
    bool RUNNING = false;
    bool LISTENING = false;
    long CLIENTS = 0;
    bool RECEIVED = false;
    String RX_TOPIC = String();
    String RX_PAYLOAD = String();
    long RX_QOS = 0;
    bool RX_RETAINED = false;
    bool PUBLISHED = false;
    long DROPS = 0;
    long ERR = 0;
    SEND = flpUserMqttBroker.running() && !demoMqttPublishSent;
PUBLISHED = false;
RECEIVED = false;
if (!ENABLE) {
    if (flpUserMqttRunning) flpUserMqttBroker.end();
    flpUserMqttRunning = false;
    flpUserMqttAttempted = false;
    flpUserMqttError = 0;
    flpUserMqttRxPending = false;
} else if (!flpUserMqttRunning && !flpUserMqttAttempted) {
    FLProgNetworkInterface *flpUserMqttNetwork = nullptr;
    if (NET_ID >= 0 && NET_ID < 255)
        flpUserMqttNetwork = flprogNetworkDevices.getDevice((FLProgNetworkDeviceId)NET_ID);
    if (flpUserMqttNetwork == nullptr) {
        flpUserMqttError = 100; // Interface ID is not registered in this project.
    } else {
        flpUserMqttAttempted = true;
        if (PORT < 1 || PORT > 65535 || MAX_CLIENTS < 1 ||
            MAX_CLIENTS > FLPROG_MQTT_BROKER_MAX_CLIENTS) {
            flpUserMqttError = 101;
        } else if ((USER.length() > 0 && memchr(USER.c_str(), 0, USER.length()) != nullptr) ||
                   (PASSWORD.length() > 0 && memchr(PASSWORD.c_str(), 0, PASSWORD.length()) != nullptr)) {
            flpUserMqttError = FLPROG_MQTT_BROKER_ERROR_CREDENTIALS;
        } else if ((USER.length() == 0) != (PASSWORD.length() == 0)) {
            flpUserMqttError = FLPROG_MQTT_BROKER_ERROR_CREDENTIALS;
        } else {
            if (USER.length() == 0) flpUserMqttBroker.clearCredentials();
            if (USER.length() != 0 &&
                !flpUserMqttBroker.setCredentials(USER.c_str(), PASSWORD.c_str())) {
                flpUserMqttError = flpUserMqttBroker.error();
            } else {
                flpUserMqttBroker.setMessageCallbackEx(
                    [](const char *topic, const uint8_t *payload, size_t length,
                       uint8_t qos, bool retained, void *context) {
                        (void)context;
                        if (topic == nullptr) {
                            flpUserMqttError = 102;
                            return;
                        }
                        const size_t topicLength = strlen(topic);
                        if (topicLength >= sizeof(flpUserMqttRxTopic) ||
                            length >= sizeof(flpUserMqttRxPayload) ||
                            (length > 0 && (payload == nullptr || memchr(payload, 0, length) != nullptr))) {
                            flpUserMqttError = 102; // Bounded text data; NUL payloads are rejected.
                            return;
                        }
                        memcpy(flpUserMqttRxTopic, topic, topicLength);
                        flpUserMqttRxTopic[topicLength] = 0;
                        if (length > 0) memcpy(flpUserMqttRxPayload, payload, length);
                        flpUserMqttRxPayload[length] = 0;
                        flpUserMqttRxQos = qos;
                        flpUserMqttRxRetained = retained;
                        flpUserMqttRxPending = true;
                        flpUserMqttError = 0;
                    }, nullptr);
                if (flpUserMqttBroker.begin(*flpUserMqttNetwork,
                        (uint16_t)PORT, 0, (uint8_t)MAX_CLIENTS)) {
                    flpUserMqttRunning = true;
                    flpUserMqttError = 0;
                } else flpUserMqttError = flpUserMqttBroker.error();
            }
        }
    }
}
if (flpUserMqttRxPending) {
    RECEIVED = true;
    RX_TOPIC = String(flpUserMqttRxTopic);
    RX_PAYLOAD = String(flpUserMqttRxPayload);
    RX_QOS = (long)flpUserMqttRxQos;
    RX_RETAINED = flpUserMqttRxRetained;
    flpUserMqttRxPending = false;
}
if (SEND && !flpUserMqttPrevSend) {
    if (!flpUserMqttRunning) flpUserMqttError = FLPROG_MQTT_BROKER_ERROR_CONFIG;
    else if (TOPIC.length() == 0 || TOPIC.length() >= 64 ||
             (TOPIC.length() > 0 && memchr(TOPIC.c_str(), 0, TOPIC.length()) != nullptr) ||
             QOS < 0 || QOS > 2 ||
             PAYLOAD.length() > FLPROG_MQTT_BROKER_PACKET_CAPACITY) {
        flpUserMqttError = 103;
    } else if (PAYLOAD.length() > 0 && memchr(PAYLOAD.c_str(), 0, PAYLOAD.length()) != nullptr) {
        flpUserMqttError = 104;
    } else {
        PUBLISHED = flpUserMqttBroker.publishQos(TOPIC.c_str(),
            reinterpret_cast<const uint8_t *>(PAYLOAD.c_str()), PAYLOAD.length(),
            (uint8_t)QOS, RETAIN);
        if (!PUBLISHED) flpUserMqttError = flpUserMqttBroker.error();
        else flpUserMqttError = 0;
    }
}
flpUserMqttPrevSend = SEND;
RUNNING = flpUserMqttRunning && flpUserMqttBroker.running();
LISTENING = flpUserMqttRunning && flpUserMqttBroker.listening();
CLIENTS = (long)flpUserMqttBroker.connectedClients();
DROPS = (long)(flpUserMqttBroker.liveDeliveryDrops() > 0x7FFFFFFFUL ?
    0x7FFFFFFFUL : flpUserMqttBroker.liveDeliveryDrops());
ERR = (long)flpUserMqttError;
    if (PUBLISHED) demoMqttPublishSent = true;
    if (RECEIVED) { demoMqttReceived = true; demoMqttLastTopic = RX_TOPIC; demoMqttLastPayload = RX_PAYLOAD; }
}

void setup() {
    WiFi.persistent(false);
    demoNetwork.setAutoConnect(false);
    demoNetwork.networkMode(FLPROG_NETWORK_MODE_WIFI);
    demoNetwork.clientOff();
    demoNetwork.workMode(true);
    demoNetwork.setAccessPointSsid(DEMO_SSID);
    demoNetwork.setAccessPointPassword(DEMO_PASSWORD);
    demoNetwork.setAccessPointMaxClients(4);
    demoNetwork.accessPointOn();
    (void)flprogNetworkDevices.registerDevice((FLProgNetworkDeviceId)1, &demoNetwork);
}

void loop() {
    demoNetwork.pool();
    websocketBlockTick();
    mqttBrokerBlockTick();
}
