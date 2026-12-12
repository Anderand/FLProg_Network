import threading
import time
import sys
import paho.mqtt.client as mqtt

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 18883
messages = []
connected = threading.Event()
subscribed = threading.Event()
delivered = threading.Event()

def make_client(client_id):
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id, protocol=mqtt.MQTTv311)
    client.username_pw_set("panel-user", "panel-pass")
    return client

def on_connect(client, _userdata, _flags, reason_code, _properties):
    assert reason_code == 0, f"connect rejected: {reason_code}"
    connected.set()
    client.subscribe("qa/#", qos=2)

def on_subscribe(_client, _userdata, _mid, reason_codes, _properties):
    assert all(getattr(code, "value", code) <= 2 for code in reason_codes), reason_codes
    subscribed.set()

def on_message(_client, _userdata, msg):
    messages.append((msg.topic, msg.payload.decode(), msg.qos, msg.retain))
    if len(messages) >= 2:
        delivered.set()

subscriber = make_client("paho-subscriber")
subscriber.on_connect = on_connect
subscriber.on_subscribe = on_subscribe
subscriber.on_message = on_message
subscriber.connect(HOST, PORT, 30)
subscriber.loop_start()
assert connected.wait(5), "subscriber did not connect"
assert subscribed.wait(5), "subscriber was not granted a subscription"

publisher = make_client("paho-publisher")
publisher.connect(HOST, PORT, 30)
publisher.loop_start()
time.sleep(0.2)
info1 = publisher.publish("qa/one", b"qos-one", qos=1, retain=False)
assert info1.rc == mqtt.MQTT_ERR_SUCCESS
info1.wait_for_publish(timeout=5)
info2 = publisher.publish("qa/two", b"qos-two-retained", qos=2, retain=True)
assert info2.rc == mqtt.MQTT_ERR_SUCCESS
info2.wait_for_publish(timeout=5)
assert delivered.wait(5), f"subscriber did not receive both messages: {messages}"
assert messages[0][:3] == ("qa/one", "qos-one", 1), messages
assert messages[1][:3] == ("qa/two", "qos-two-retained", 2), messages

subscriber.loop_stop(); subscriber.disconnect()
time.sleep(0.2)
reconnect_messages = []
reconnected = threading.Event()
resub = threading.Event()
def on_reconnect(client, _userdata, _flags, reason_code, _properties):
    assert reason_code == 0
    reconnected.set()
    client.subscribe("qa/two", qos=1)
def on_resub(_client, _userdata, _mid, _codes, _properties):
    resub.set()
def on_retained(_client, _userdata, msg):
    reconnect_messages.append((msg.topic, msg.payload.decode(), msg.qos, msg.retain))
re = make_client("paho-reconnect")
re.on_connect = on_reconnect
re.on_subscribe = on_resub
re.on_message = on_retained
re.connect(HOST, PORT, 30); re.loop_start()
assert reconnected.wait(5) and resub.wait(5), "retained subscriber setup failed"
deadline = time.time()+5
while not reconnect_messages and time.time()<deadline: time.sleep(0.02)
assert reconnect_messages == [("qa/two", "qos-two-retained", 1, True)], reconnect_messages
re.loop_stop(); re.disconnect(); publisher.loop_stop(); publisher.disconnect()
print("PASS Paho TCP: authenticated connect, QoS1/QoS2 publish acknowledgements and fanout, retained QoS downgrade/reconnect")
