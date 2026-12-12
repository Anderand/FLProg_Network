# coding: utf-8
"""Compile and exercise loop code extracted from both current UBI files."""
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET

HOST = Path(__file__).resolve().parent
BLOCKS = HOST.parent
VSVARS = Path(r'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat')
CL = Path(r'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC\14.51.36231\bin\Hostx64\x64\cl.exe')


def extract(filename):
    path = BLOCKS / filename
    tree = ET.parse(path)
    block = next(n for n in tree.getroot().iter('sixx.object') if n.get('sixx.type') == 'CodeUserBlock')
    loop_part = next(n for n in block if n.get('sixx.name') == 'loopCodePart')
    loop_code = next(n.text or '' for n in loop_part if n.get('sixx.name') == 'code')
    declare_part = next(n for n in block if n.get('sixx.name') == 'declareCodePart')
    code_collection = next(n for n in declare_part if n.get('sixx.name') == 'code')
    declarations = []
    for node in code_collection:
        if node.get('sixx.type') != 'CodeUserBlockDeclareStandartBlock':
            continue
        values = {child.get('sixx.name'): child.text or '' for child in node}
        declarations.append(values['firstPart'] + ' ' + values['name'] + values['lastPart'])
    return '\n'.join(declarations), loop_code


def main():
    if not VSVARS.is_file() or not CL.is_file():
        raise SystemExit('MSVC Build Tools 18 were not found; test requires cl.exe')
    ws_declarations, ws_code = extract('FLProg_Network_WebSocket_Server.ubi')
    mqtt_declarations, mqtt_code = extract('FLProg_Network_Local_MQTT_Broker.ubi')

    demo = (BLOCKS / 'NetworkBlocks_S3_Demo' / 'NetworkBlocks_S3_Demo.ino').read_text(encoding='utf-8')
    for expected in ('bool ENABLE = true;', 'long PORT = 8080;', 'long PORT = 1883;',
                     'String USER = String("demo")', 'String PASSWORD = String("demo-only-29")',
                     'String TOPIC = String("demo/panel/s3")',
                     'String PAYLOAD = String("hello from local broker")',
                     'long QOS = 1;', 'bool RETAIN = true;',
                     'if (PUBLISHED) demoMqttPublishSent = true;'):
        assert expected in demo, f'demo configuration missing: {expected}'
    ws_demo_send = next(line.split('=', 1)[1].strip().rstrip(';') for line in demo.splitlines()
                        if line.strip().startswith('SEND = flpUserWsServer.listening()'))
    mqtt_demo_send = next(line.split('=', 1)[1].strip().rstrip(';') for line in demo.splitlines()
                          if line.strip().startswith('SEND = flpUserMqttBroker.running()'))

    harness = r'''#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <string>

class String {
public:
    String() = default;
    String(const char *s) : value_(s ? s : "") {}
    String(const std::string &s) : value_(s) {}
    const char *c_str() const { return value_.c_str(); }
    size_t length() const { return value_.size(); }
    String &operator=(const String &) = default;
private:
    std::string value_;
};

struct FLProgNetworkInterface {};
typedef uint8_t FLProgNetworkDeviceId;
struct MockRegistry {
    bool available = false;
    FLProgNetworkInterface net;
    FLProgNetworkInterface *getDevice(FLProgNetworkDeviceId id) { return available && id == 1 ? &net : nullptr; }
} flprogNetworkDevices;

#define FLPROG_HTTP_SERVER_MAX_CLIENTS 2
#define FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES 256U
#define FLPROG_MQTT_BROKER_MAX_CLIENTS 4U
#define FLPROG_MQTT_BROKER_PACKET_CAPACITY 256U
#define FLPROG_MQTT_BROKER_ERROR_CREDENTIALS 4U
#define FLPROG_MQTT_BROKER_ERROR_CONFIG 1U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT 1U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT 2U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT 3U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_BINARY 4U

class FLProgNetworkHttpServer {
public:
    using Callback = std::function<void(FLProgNetworkHttpServer *, uint32_t, uint8_t, const uint8_t *, uint16_t)>;
    bool addWebSocketHandler(const char *, Callback cb) { ++addCount; callback = cb; return true; }
    bool begin(FLProgNetworkInterface &, uint16_t port, uint8_t, uint8_t clientLimit) {
        ++beginCount; lastPort = port; lastClients = clientLimit; isListening = true; return true;
    }
    void end() { ++endCount; isListening = false; clients = 0; }
    bool listening() const { return isListening; }
    uint8_t clientCount() const { return clients; }
    uint8_t error() const { return 0; }
    uint8_t registrationError() const { return 0; }
    bool sendWebSocketText(uint32_t, const char *p, uint16_t n) {
        ++sentCount; lastSent.assign(p, n); return acceptSend;
    }
    void emitConnect(uint32_t id) { clients = 1; callback(this, id, FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT, nullptr, 0); }
    void emitDisconnect(uint32_t id) { clients = 0; callback(this, id, FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT, nullptr, 0); }
    void emitText(uint32_t id, const uint8_t *p, uint16_t n) { callback(this, id, FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT, p, n); }
    uint32_t addCount = 0, beginCount = 0, endCount = 0, sentCount = 0;
    uint16_t lastPort = 0;
    uint8_t lastClients = 0, clients = 0;
    bool isListening = false, acceptSend = true;
    std::string lastSent;
    Callback callback;
};

class FLProgNetworkMqttBroker {
public:
    using Callback = std::function<void(const char *, const uint8_t *, size_t, uint8_t, bool, void *)>;
    bool setCredentials(const char *u, const char *p) {
        ++setCredentialsCount;
        if (!u || !p || !*u || !*p) { errorCode = FLPROG_MQTT_BROKER_ERROR_CREDENTIALS; return false; }
        user = u; password = p; return true;
    }
    void clearCredentials() { user.clear(); password.clear(); ++clearCredentialsCount; }
    bool begin(FLProgNetworkInterface &, uint16_t port, uint8_t, uint8_t clientLimit) {
        ++beginCount; lastPort = port; lastClients = clientLimit; active = true; listeningState = true; return true;
    }
    void end() { ++endCount; active = false; listeningState = false; clients = 0; }
    bool running() const { return active; }
    bool listening() const { return listeningState; }
    uint8_t error() const { return errorCode; }
    uint8_t connectedClients() const { return clients; }
    uint32_t liveDeliveryDrops() const { return drops; }
    void setMessageCallbackEx(Callback cb, void *) { callback = cb; }
    bool publishQos(const char *t, const uint8_t *p, size_t n, uint8_t q, bool r) {
        if (!acceptPublish) return false;
        ++publishCount; topic = t; payload.assign(reinterpret_cast<const char *>(p), n);
        qos = q; retained = r; return true;
    }
    void emit(const char *t, const uint8_t *p, size_t n, uint8_t q, bool r) { callback(t, p, n, q, r, nullptr); }
    bool active = false, listeningState = false, acceptPublish = true, retained = false;
    uint8_t clients = 0, lastClients = 0, qos = 0, errorCode = 0;
    uint16_t lastPort = 0;
    uint32_t beginCount = 0, endCount = 0, publishCount = 0, clearCredentialsCount = 0, setCredentialsCount = 0, drops = 0;
    std::string user, password, topic, payload;
    Callback callback;
};

'''+ws_declarations+r'''
'''+mqtt_declarations+r'''

static bool wsRunningOut, wsReceivedOut, wsSendOkOut;
static bool demoWsWelcomeSent = false;
static bool demoMqttPublishSent = false;
static long wsClientsOut, wsErrorOut;
static String wsRxOut;
static bool mqttRunningOut, mqttListeningOut, mqttReceivedOut, mqttPublishedOut, mqttRetainedOut;
static long mqttClientsOut, mqttErrorOut, mqttRxQosOut, mqttDropsOut;
static String mqttRxTopicOut, mqttRxPayloadOut;

void wsTick(bool enable, long netId, long port, long clients, bool send, const String &text) {
    bool ENABLE = enable; long NET_ID = netId, PORT = port, MAX_CLIENTS = clients;
    bool SEND = send; String TEXT = text;
    bool RUNNING = false; long CLIENTS = 0; bool RECEIVED = false; String RX_TEXT;
    bool SEND_OK = false; long ERR = 0;
'''+ws_code+r'''
    wsRunningOut = RUNNING; wsClientsOut = CLIENTS; wsReceivedOut = RECEIVED;
    wsRxOut = RX_TEXT; wsSendOkOut = SEND_OK; wsErrorOut = ERR;
}

void mqttTick(bool enable, long netId, long port, long clients, const String &userIn,
              const String &passwordIn, bool send, const String &topicIn,
              const String &payloadIn, long qosIn, bool retainIn) {
    bool ENABLE = enable; long NET_ID = netId, PORT = port, MAX_CLIENTS = clients;
    String USER = userIn, PASSWORD = passwordIn; bool SEND = send;
    String TOPIC = topicIn, PAYLOAD = payloadIn; long QOS = qosIn; bool RETAIN = retainIn;
    bool RUNNING = false; bool LISTENING = false; long CLIENTS = 0; bool RECEIVED = false; String RX_TOPIC, RX_PAYLOAD;
    long RX_QOS = 0; bool RX_RETAINED = false; bool PUBLISHED = false; long DROPS = 0; long ERR = 0;
'''+mqtt_code+r'''
    mqttRunningOut = RUNNING; mqttListeningOut = LISTENING; mqttClientsOut = CLIENTS; mqttReceivedOut = RECEIVED;
    mqttRxTopicOut = RX_TOPIC; mqttRxPayloadOut = RX_PAYLOAD; mqttRxQosOut = RX_QOS;
    mqttRetainedOut = RX_RETAINED; mqttPublishedOut = PUBLISHED; mqttDropsOut = DROPS; mqttErrorOut = ERR;
}

int main() {
    // Interface discovery is retried until the project registry contains NET_ID.
    wsTick(true, 1, 8080, 2, false, String());
    assert(wsErrorOut == 100 && flpUserWsServer.beginCount == 0 && flpUserWsServer.addCount == 0);
    mqttTick(true, 1, 1883, 4, String(""), String(""), false, String(), String(), 0, false);
    assert(mqttErrorOut == 100 && flpUserMqttBroker.beginCount == 0);

    flprogNetworkDevices.available = true;
    wsTick(true, 1, 8080, 2, false, String());
    assert(wsRunningOut && flpUserWsServer.lastPort == 8080 && flpUserWsServer.addCount == 1);
    flpUserWsServer.emitConnect(88);
    bool demoWsSend = DEMO_WS_SEND;
    wsTick(true, 1, 8080, 2, demoWsSend, String("hello from WebSocket block"));
    if (wsSendOkOut) demoWsWelcomeSent = true;
    assert(demoWsSend && demoWsWelcomeSent && flpUserWsServer.lastSent == "hello from WebSocket block");
    demoWsSend = DEMO_WS_SEND;
    assert(!demoWsSend);
    flpUserWsServer.emitConnect(77);
    const uint8_t badWs[] = {'A', 0, 'B'};
    flpUserWsServer.emitText(77, badWs, sizeof(badWs));
    wsTick(true, 1, 8080, 2, false, String());
    assert(!wsReceivedOut && wsErrorOut == 102 && flpUserWsServer.sentCount == 1 &&
           flpUserWsServer.lastSent == "hello from WebSocket block");

    const uint8_t goodWs[] = {'h','i'};
    flpUserWsServer.emitText(77, goodWs, sizeof(goodWs));
    wsTick(true, 1, 8080, 2, false, String());
    assert(wsReceivedOut && std::string(wsRxOut.c_str()) == "hi");
    assert(flpUserWsServer.sentCount == 2 && flpUserWsServer.lastSent == "hi");
    wsTick(true, 1, 8080, 2, true, String("project text"));
    assert(wsSendOkOut && flpUserWsServer.sentCount == 3 && flpUserWsServer.lastSent == "project text");
    wsTick(true, 1, 8080, 2, true, String("project text"));
    assert(flpUserWsServer.sentCount == 3); // SEND is edge-triggered.
    wsTick(true, 1, 8080, 2, false, String());
    wsTick(true, 1, 8080, 2, true, String(std::string("x\0y", 3)));
    assert(!wsSendOkOut && wsErrorOut == 109 && flpUserWsServer.sentCount == 3);
    wsTick(false, 1, 8080, 2, false, String());
    assert(!wsRunningOut && flpUserWsServer.endCount == 1);
    wsTick(true, 1, 8080, 2, false, String());
    assert(wsRunningOut && flpUserWsServer.beginCount == 2 && flpUserWsServer.addCount == 1);

    // A partial credentials pair must not start the broker.
    mqttTick(true, 1, 1883, 4, String(std::string("user\0hidden", 11)), String("secret"), false, String(), String(), 0, false);
    assert(mqttErrorOut == FLPROG_MQTT_BROKER_ERROR_CREDENTIALS && !flpUserMqttBroker.running() &&
           flpUserMqttBroker.setCredentialsCount == 0);
    mqttTick(false, 1, 1883, 4, String(), String(), false, String(), String(), 0, false);
    mqttTick(true, 1, 1883, 4, String("demo"), String(std::string("pass\0hidden", 11)), false, String(), String(), 0, false);
    assert(mqttErrorOut == FLPROG_MQTT_BROKER_ERROR_CREDENTIALS && !flpUserMqttBroker.running() &&
           flpUserMqttBroker.setCredentialsCount == 0);
    mqttTick(false, 1, 1883, 4, String(), String(), false, String(), String(), 0, false);
    mqttTick(true, 1, 1883, 4, String("demo"), String(""), false, String(), String(), 0, false);
    assert(mqttErrorOut == FLPROG_MQTT_BROKER_ERROR_CREDENTIALS && !flpUserMqttBroker.running());
    mqttTick(false, 1, 1883, 4, String(), String(), false, String(), String(), 0, false);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false, String(), String(), 0, false);
    assert(mqttRunningOut && flpUserMqttBroker.user == "demo" && flpUserMqttBroker.password == "secret");
    flpUserMqttBroker.listeningState = false;
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false, String(), String(), 0, false);
    assert(mqttRunningOut && !mqttListeningOut);
    flpUserMqttBroker.listeningState = true;
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false, String(), String(), 0, false);
    assert(mqttRunningOut && mqttListeningOut);
    bool demoMqttSend = DEMO_MQTT_SEND;
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), demoMqttSend,
             String("demo/panel/s3"), String("hello from local broker"), 1, true);
    if (mqttPublishedOut) demoMqttPublishSent = true;
    assert(demoMqttSend && demoMqttPublishSent && flpUserMqttBroker.topic == "demo/panel/s3" &&
           flpUserMqttBroker.payload == "hello from local broker" && flpUserMqttBroker.qos == 1 &&
           flpUserMqttBroker.retained);
    demoMqttSend = DEMO_MQTT_SEND;
    assert(!demoMqttSend);
    const uint8_t badMqtt[] = {'x', 0, 'y'};
    flpUserMqttBroker.emit("sensor/temp", badMqtt, sizeof(badMqtt), 1, true);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false, String(), String(), 0, false);
    assert(!mqttReceivedOut && mqttErrorOut == 102);
    flpUserMqttBroker.emit("sensor/temp", nullptr, 0, 0, true);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false, String(), String(), 0, false);
    assert(mqttReceivedOut && std::string(mqttRxPayloadOut.c_str()).empty() && mqttRetainedOut);
    flpUserMqttBroker.emit("sensor/temp", reinterpret_cast<const uint8_t *>("23"), 2, 1, true);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false, String(), String(), 0, false);
    assert(mqttReceivedOut && std::string(mqttRxTopicOut.c_str()) == "sensor/temp" &&
           std::string(mqttRxPayloadOut.c_str()) == "23" && mqttRxQosOut == 1 && mqttRetainedOut && mqttErrorOut == 0);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false,
             String(), String(), 0, false);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), true,
             String(std::string("demo\0hidden", 11)), String("payload"), 0, false);
    assert(!mqttPublishedOut && mqttErrorOut == 103 && flpUserMqttBroker.publishCount == 1);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false,
             String(), String(), 0, false);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), true,
             String("demo/topic"), String("retained"), 1, true);
    assert(mqttPublishedOut && flpUserMqttBroker.publishCount == 2 &&
           flpUserMqttBroker.topic == "demo/topic" && flpUserMqttBroker.payload == "retained" &&
           flpUserMqttBroker.qos == 1 && flpUserMqttBroker.retained);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), true,
             String("demo/topic"), String("retained"), 1, true);
    assert(flpUserMqttBroker.publishCount == 2); // SEND is edge-triggered.
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false,
             String(), String(), 0, false);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), true,
             String("demo/topic"), String(std::string("a\0b", 3)), 0, false);
    assert(!mqttPublishedOut && mqttErrorOut == 104 && flpUserMqttBroker.publishCount == 2);
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false,
             String(), String(), 0, false);
    flpUserMqttBroker.drops = 0x80000005UL;
    mqttTick(true, 1, 1883, 4, String("demo"), String("secret"), false,
             String(), String(), 0, false);
    assert(mqttDropsOut == 0x7fffffffL);
    mqttTick(false, 1, 1883, 4, String(), String(), false, String(), String(), 0, false);
    assert(!mqttRunningOut && flpUserMqttBroker.endCount == 1);
    mqttTick(true, 1, 1883, 4, String(), String(), false, String(), String(), 0, false);
    assert(mqttRunningOut && flpUserMqttBroker.user.empty() && flpUserMqttBroker.password.empty() &&
           flpUserMqttBroker.clearCredentialsCount >= 1);

    std::puts("PASS UBI WebSocket/MQTT lifecycle, variable binding, NUL guards, retained QoS, edge SEND, and DROPS saturation");
    return 0;
}
'''.replace('DEMO_WS_SEND', ws_demo_send).replace('DEMO_MQTT_SEND', mqtt_demo_send)

    with tempfile.TemporaryDirectory(prefix='ubi-host-', dir=HOST) as temp_name:
        temp = Path(temp_name)
        cpp = temp / 'ubi_host.cpp'
        exe = temp / 'ubi_host.exe'
        batch = temp / 'build-and-run.cmd'
        cpp.write_text(harness, encoding='utf-8')
        batch.write_text('\r\n'.join([
            '@echo off',
            f'call "{VSVARS}" >nul',
            'if errorlevel 1 exit /b 1',
            f'"{CL}" /nologo /EHsc /std:c++14 /W4 /Fo:"{temp / "ubi_host.obj"}" /Fe:"{exe}" ubi_host.cpp',
            'if errorlevel 1 exit /b 1',
            'ubi_host.exe',
            'exit /b %errorlevel%', ''
        ]), encoding='utf-8')
        result = subprocess.run(['cmd.exe', '/d', '/c', str(batch)], cwd=temp,
                                capture_output=True, text=True, timeout=30, check=False)
        if result.returncode:
            raise AssertionError(f'host C++ test failed ({result.returncode}):\n{result.stdout}\n{result.stderr}')
        assert 'PASS UBI WebSocket/MQTT' in result.stdout, result.stdout
        print(result.stdout.strip())


if __name__ == '__main__':
    main()
