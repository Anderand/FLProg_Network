# coding: utf-8
"""Build two FLProg Basic user blocks and an extracted S3 compile sketch."""
from pathlib import Path
import uuid
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent
OUT = ROOT
DEMO = ROOT / 'NetworkBlocks_S3_Demo' / 'NetworkBlocks_S3_Demo.ino'
NAMESPACE = uuid.UUID('76f3e663-3615-414b-8fc4-479ecf32cbd9')

WS_DECL = [
    ('static FLProgNetworkHttpServer', 'flpUserWsServer', ';'),
    ('static bool', 'flpUserWsRouteAdded', ' = false;'),
    ('static bool', 'flpUserWsRunning', ' = false;'),
    ('static bool', 'flpUserWsAttempted', ' = false;'),
    ('static bool', 'flpUserWsPrevSend', ' = false;'),
    ('static bool', 'flpUserWsRxPending', ' = false;'),
    ('static uint32_t', 'flpUserWsSession', ' = 0;'),
    ('static char', 'flpUserWsRxText[129]', ' = {};'),
    ('static uint16_t', 'flpUserWsRxLength', ' = 0;'),
    ('static uint8_t', 'flpUserWsError', ' = 0;'),
]

WS_LOOP = r'''SEND_OK = false;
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
ERR = (long)flpUserWsError;'''

MQTT_DECL = [
    ('static FLProgNetworkMqttBroker', 'flpUserMqttBroker', ';'),
    ('static bool', 'flpUserMqttRunning', ' = false;'),
    ('static bool', 'flpUserMqttAttempted', ' = false;'),
    ('static bool', 'flpUserMqttPrevSend', ' = false;'),
    ('static bool', 'flpUserMqttRxPending', ' = false;'),
    ('static bool', 'flpUserMqttRxRetained', ' = false;'),
    ('static uint8_t', 'flpUserMqttRxQos', ' = 0;'),
    ('static uint8_t', 'flpUserMqttError', ' = 0;'),
    ('static char', 'flpUserMqttRxTopic[64]', ' = {};'),
    ('static char', 'flpUserMqttRxPayload[129]', ' = {};'),
]

MQTT_LOOP = r'''PUBLISHED = false;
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
ERR = (long)flpUserMqttError;'''


class Builder:
    def __init__(self, key):
        self.key = key
        self.serial = 0
        self.root = self.obj(None, 'BlocksLibraryElement', env='Arduino')
        self.block = self.obj(self.root, 'CodeUserBlock', 'typeClass', env='Arduino')

    def obj(self, parent, typ, name=None, text=None, env='Core'):
        sid = str(self.serial)
        self.serial += 1
        attrs = {'sixx.id': sid, 'sixx.type': typ, 'sixx.env': env}
        if name:
            attrs['sixx.name'] = name
        node = ET.SubElement(parent, 'sixx.object', attrs) if parent is not None else ET.Element('sixx.object', attrs)
        node.text = text
        return node

    def string(self, parent, name, value):
        return self.obj(parent, 'String', name, value)

    def flag(self, parent, name, value):
        ET.SubElement(parent, 'sixx.object', {'sixx.name': name, 'sixx.type': value, 'sixx.env': 'Core'})

    def pin(self, parent, name, data_type, is_input):
        adaptor = self.obj(parent, 'InputsOutputsAdaptorForUserBlock', env='Arduino')
        self.string(adaptor, 'id', str(uuid.uuid5(NAMESPACE, f'{self.key}/adaptor/{self.serial}')))
        port = self.obj(adaptor, 'UniversalBlockInputOutput', 'object', env='Arduino')
        self.string(port, 'id', str(uuid.uuid5(NAMESPACE, f'{self.key}/port/{self.serial}')))
        ET.SubElement(port, 'sixx.object', {'sixx.name': 'block', 'sixx.idref': '1'})
        self.obj(port, data_type + 'DataType', 'type', env='Arduino')
        self.flag(port, 'isInput', 'True' if is_input else 'False')
        self.string(port, 'name', name)
        self.flag(port, 'isNot', 'False')
        self.string(adaptor, 'comment', '')

    def build(self, title, key, inputs, outputs, declarations, loop_code, info):
        self.string(self.block, 'id', str(uuid.uuid5(NAMESPACE, f'{key}/block')))
        self.obj(self.block, 'OrderedCollection', 'blocks')
        self.string(self.block, 'label', title)
        self.string(self.block, 'name', title)
        for group, pins, is_input in (('inputs', inputs, True), ('outputs', outputs, False)):
            collection = self.obj(self.block, 'OrderedCollection', group)
            for pin_name, pin_type in pins:
                self.pin(collection, pin_name, pin_type, is_input)
        for name in ('variables', 'parametrs', 'userLibraries'):
            self.obj(self.block, 'OrderedCollection', name)
        self.string(self.block, 'info', info)
        for name, kind, code in (('loopCodePart', 'Loop', loop_code), ('setupCodePart', 'Setup', '')):
            section = self.obj(self.block, 'CodeUserBlock' + kind + 'CodePart', name, env='Arduino')
            self.string(section, 'code', code)
        section = self.obj(self.block, 'CodeUserBlockDeclareCodePart', 'declareCodePart', env='Arduino')
        code = self.obj(section, 'OrderedCollection', 'code')
        for include in ('<flprogNetwork.h>', '<string.h>', '<service/flprogNetworkHttpServer.h>' if key == 'websocket' else '<service/flprogNetworkMqttBroker.h>'):
            item = self.obj(code, 'CodeUserBlockDeclareDefineBlock', env='Arduino')
            self.string(item, 'define', '#include')
            self.string(item, 'name', include)
        for first_part, name, last_part in declarations:
            node = self.obj(code, 'CodeUserBlockDeclareStandartBlock', env='Arduino')
            self.string(node, 'name', name)
            self.string(node, 'firstPart', first_part)
            self.string(node, 'lastPart', last_part)
        functions = self.obj(self.block, 'CodeUserBlockFunctuinCodePart', 'functionCodePart', env='Arduino')
        self.obj(functions, 'OrderedCollection', 'code')
        self.flag(self.block, 'notCanManyUse', 'True')
        path = OUT / (title.replace(' ', '_') + '.ubi')
        ET.ElementTree(self.root).write(path, encoding='utf-16', xml_declaration=False)
        return path


def build_blocks():
    ws = Builder('flprog-network/websocket-server/v1')
    ws_path = ws.build(
        'FLProg Network WebSocket Server', 'websocket',
        [('ENABLE', 'Boolean'), ('NET_ID', 'Long'), ('PORT', 'Long'), ('MAX_CLIENTS', 'Long'), ('SEND', 'Boolean'), ('TEXT', 'String')],
        [('RUNNING', 'Boolean'), ('CLIENTS', 'Long'), ('RECEIVED', 'Boolean'), ('RX_TEXT', 'String'), ('SEND_OK', 'Boolean'), ('ERR', 'Long')],
        WS_DECL, WS_LOOP,
        'Uses the registered FLProg network interface. Dedicated WebSocket listener on an unused port (default 8080); echoes bounded text frames. RX_TEXT is a single latest value, not a message queue.')
    mqtt = Builder('flprog-network/local-mqtt-broker/v1')
    mqtt_path = mqtt.build(
        'FLProg Network Local MQTT Broker', 'mqtt-broker',
        [('ENABLE', 'Boolean'), ('NET_ID', 'Long'), ('PORT', 'Long'), ('MAX_CLIENTS', 'Long'), ('USER', 'String'), ('PASSWORD', 'String'), ('SEND', 'Boolean'), ('TOPIC', 'String'), ('PAYLOAD', 'String'), ('QOS', 'Long'), ('RETAIN', 'Boolean')],
        [('RUNNING', 'Boolean'), ('LISTENING', 'Boolean'), ('CLIENTS', 'Long'), ('RECEIVED', 'Boolean'), ('RX_TOPIC', 'String'), ('RX_PAYLOAD', 'String'), ('RX_QOS', 'Long'), ('RX_RETAINED', 'Boolean'), ('PUBLISHED', 'Boolean'), ('DROPS', 'Long'), ('ERR', 'Long')],
        MQTT_DECL, MQTT_LOOP,
        'Starts the built-in FLProg MQTT broker on an unused port (default 1883) using the registered network interface. Text bindings are bounded to 63 topic bytes and 128 payload bytes; callbacks expose the latest message per cycle. DROPS counts rejected per-subscriber live delivery.')
    return ws_path, mqtt_path


def validate(path):
    tree = ET.parse(path)
    root = tree.getroot()
    assert root.get('sixx.type') == 'BlocksLibraryElement'
    block = next(node for node in root.iter('sixx.object') if node.get('sixx.type') == 'CodeUserBlock')
    ids = [node.get('sixx.id') for node in root.iter('sixx.object') if node.get('sixx.id') is not None]
    assert len(ids) == len(set(ids)), f'duplicate sixx.id in {path.name}'
    id_set = set(ids)
    for node in root.iter('sixx.object'):
        ref = node.get('sixx.idref')
        if ref is not None:
            assert ref in id_set, f'unresolved idref {ref}'
    value_ids = [node.text for node in root.iter('sixx.object')
                 if node.get('sixx.type') == 'String' and node.get('sixx.name') == 'id']
    assert len(value_ids) == len(set(value_ids)), f'duplicate semantic id in {path.name}'
    pin_sets = {}
    for group in ('inputs', 'outputs'):
        collection = next(n for n in block if n.get('sixx.name') == group)
        names = []
        for pin in collection.findall("sixx.object[@sixx.type='InputsOutputsAdaptorForUserBlock']"):
            port = next(n for n in pin if n.get('sixx.type') == 'UniversalBlockInputOutput')
            name = next(n.text for n in port if n.get('sixx.name') == 'name')
            names.append(name)
        assert len(names) == len(set(names)), f'duplicate {group} pin name'
        pin_sets[group] = names
    assert set(pin_sets['inputs']).isdisjoint(pin_sets['outputs']), 'input/output pin collision'
    loop = next(n for n in block if n.get('sixx.name') == 'loopCodePart')
    loop_code = next(n.text or '' for n in loop if n.get('sixx.name') == 'code')
    declarations = next(n for n in block if n.get('sixx.name') == 'declareCodePart')
    decl_collection = next(n for n in declarations if n.get('sixx.name') == 'code')
    emitted = []
    for node in decl_collection:
        if node.get('sixx.type') == 'CodeUserBlockDeclareDefineBlock':
            define = next(n.text for n in node if n.get('sixx.name') == 'define')
            name = next(n.text for n in node if n.get('sixx.name') == 'name')
            emitted.append(f'{define} {name}')
        elif node.get('sixx.type') == 'CodeUserBlockDeclareStandartBlock':
            first = next(n.text or '' for n in node if n.get('sixx.name') == 'firstPart')
            name = next(n.text or '' for n in node if n.get('sixx.name') == 'name')
            last = next(n.text or '' for n in node if n.get('sixx.name') == 'lastPart')
            emitted.append(first + ' ' + name + last)
    typed_pins = {}
    for group in ('inputs', 'outputs'):
        collection = next(n for n in block if n.get('sixx.name') == group)
        typed_pins[group] = []
        for pin in collection.findall("sixx.object[@sixx.type='InputsOutputsAdaptorForUserBlock']"):
            port = next(n for n in pin if n.get('sixx.type') == 'UniversalBlockInputOutput')
            name = next(n.text for n in port if n.get('sixx.name') == 'name')
            dtype = next(n.get('sixx.type') for n in port if n.get('sixx.name') == 'type')
            typed_pins[group].append((name, dtype[:-8] if dtype.endswith('DataType') else dtype))
    return typed_pins, loop_code, '\n'.join(emitted)


def make_demo(ws_info, mqtt_info):
    ws_pins, ws_code, ws_declarations = ws_info
    mqtt_pins, mqtt_code, mqtt_declarations = mqtt_info
    assert 'addWebSocketHandler' in ws_code and 'sendWebSocketText' in ws_code
    assert 'flprogNetworkDevices.getDevice' in ws_code
    assert 'FLProgNetworkMqttBroker' in mqtt_declarations and 'publishQos' in mqtt_code
    assert 'listening()' in mqtt_code and 'LISTENING = flpUserMqttRunning && flpUserMqttBroker.listening()' in mqtt_code
    assert 'setMessageCallbackEx' in mqtt_code and 'flprogNetworkDevices.getDevice' in mqtt_code
    assert 'memchr(payload, 0, length)' in ws_code and 'memchr(payload, 0, length)' in mqtt_code
    assert 'liveDeliveryDrops()' in mqtt_code and '0x7FFFFFFFUL' in mqtt_code
    def locals_for(pins, overrides):
        types = {'Boolean': 'bool', 'Long': 'long', 'String': 'String'}
        defaults = {'Boolean': 'false', 'Long': '0', 'String': 'String()'}
        return '\n'.join(f'    {types[typ]} {name} = {overrides.get(name, defaults[typ])};'
                         for name, typ in pins['inputs'] + pins['outputs'])
    demo = f'''// Generated from the two .ubi files by build_blocks.py.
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
{ws_declarations}
{mqtt_declarations}

void websocketBlockTick() {{
{locals_for(ws_pins, {'ENABLE': 'true', 'NET_ID': '1', 'PORT': '8080', 'MAX_CLIENTS': '2', 'TEXT': 'String("hello from WebSocket block")'})}
    SEND = flpUserWsServer.listening() && flpUserWsSession != 0 && !demoWsWelcomeSent;
{ws_code}
    if (SEND_OK) demoWsWelcomeSent = true;
    if (RECEIVED) {{ demoWsReceived = true; demoWsLastText = RX_TEXT; }}
}}

void mqttBrokerBlockTick() {{
{locals_for(mqtt_pins, {'ENABLE': 'true', 'NET_ID': '1', 'PORT': '1883', 'MAX_CLIENTS': '4', 'USER': 'String("demo")', 'PASSWORD': 'String("demo-only-29")', 'TOPIC': 'String("demo/panel/s3")', 'PAYLOAD': 'String("hello from local broker")', 'QOS': '1', 'RETAIN': 'true'})}
    SEND = flpUserMqttBroker.running() && !demoMqttPublishSent;
{mqtt_code}
    if (PUBLISHED) demoMqttPublishSent = true;
    if (RECEIVED) {{ demoMqttReceived = true; demoMqttLastTopic = RX_TOPIC; demoMqttLastPayload = RX_PAYLOAD; }}
}}

void setup() {{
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
}}

void loop() {{
    demoNetwork.pool();
    websocketBlockTick();
    mqttBrokerBlockTick();
}}
'''
    assert 'SEND = flpUserWsServer.listening() && flpUserWsSession != 0' in demo
    assert 'SEND = flpUserMqttBroker.running() && !demoMqttPublishSent' in demo
    assert 'SEND = RUNNING &&' not in demo
    DEMO.parent.mkdir(parents=True, exist_ok=True)
    DEMO.write_bytes(demo.replace('\r\n', '\n').encode('utf-8'))


if __name__ == '__main__':
    ws_path, mqtt_path = build_blocks()
    make_demo(validate(ws_path), validate(mqtt_path))
    print(f'Validated UBI IDs/pins and extracted demo: {ws_path.name}, {mqtt_path.name}, {DEMO.relative_to(ROOT)}')
