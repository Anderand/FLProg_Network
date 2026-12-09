#include <stdint.h>
static uint32_t fakeNow = 0;
#define FLPROG_MQTT_BROKER_NOW() fakeNow
#include "../src/service/flprogNetworkMqttBrokerEngine.h"
#include <assert.h>
#include <stdint.h>
#include <memory>
#include <iostream>
#include <string>
#include <vector>

struct FakeSocket {
  std::vector<uint8_t> input;
  std::vector<uint8_t> output;
  size_t readAt = 0;
  bool open = true;
};

struct FakeClient {
  std::shared_ptr<FakeSocket> socket;
  FakeClient() : socket(std::make_shared<FakeSocket>()) {}
  explicit FakeClient(std::shared_ptr<FakeSocket> value) : socket(std::move(value)) {}
  bool connected() const { return socket && socket->open; }
  int available() const { return connected() ? static_cast<int>(socket->input.size() - socket->readAt) : 0; }
  int read() { return available() ? socket->input[socket->readAt++] : -1; }
  size_t write(uint8_t value) { return write(&value, 1); }
  size_t write(const uint8_t *data, size_t length) {
    if (!connected()) return 0;
    socket->output.insert(socket->output.end(), data, data + length);
    return length;
  }
  void stop() { if (socket) socket->open = false; }
};

using Broker = FLProgNetworkMqttBrokerEngine<FakeClient, 2, 2, 2, 128>;

struct Observation { int published = 0; int subscribed = 0; std::string topic; std::string payload; uint8_t qos = 0; bool retained = false; };
static void onPublish(void *context, const char *topic, const uint8_t *payload, size_t length, uint8_t qos, bool retained) {
  auto *seen = static_cast<Observation *>(context);
  ++seen->published; seen->topic = topic; seen->payload.assign(reinterpret_cast<const char *>(payload), length); seen->qos = qos; seen->retained = retained;
}
static void onSubscribe(void *context, const char *topic, uint8_t) {
  auto *seen = static_cast<Observation *>(context); ++seen->subscribed; seen->topic = topic;
}

static void putU16(std::vector<uint8_t> &out, size_t value) { out.push_back(static_cast<uint8_t>(value >> 8)); out.push_back(static_cast<uint8_t>(value)); }
static void putString(std::vector<uint8_t> &out, const std::string &value) { putU16(out, value.size()); out.insert(out.end(), value.begin(), value.end()); }
static std::vector<uint8_t> frame(uint8_t header, const std::vector<uint8_t> &body) {
  std::vector<uint8_t> out{header}; size_t n = body.size();
  do { uint8_t b = static_cast<uint8_t>(n % 128); n /= 128; if (n) b |= 0x80; out.push_back(b); } while (n);
  out.insert(out.end(), body.begin(), body.end()); return out;
}
static void append(FakeClient &client, const std::vector<uint8_t> &bytes) {
  client.socket->input.insert(client.socket->input.end(), bytes.begin(), bytes.end());
}
static std::vector<std::vector<uint8_t>> drainFrames(FakeClient &client) {
  std::vector<std::vector<uint8_t>> packets; const auto &data = client.socket->output; size_t i = 0;
  while (i < data.size()) {
    const size_t start = i; const uint8_t header = data[i++]; (void)header;
    size_t multiplier = 1, length = 0; uint8_t byte = 0; unsigned digits = 0;
    do { assert(i < data.size()); byte = data[i++]; length += (byte & 127) * multiplier; multiplier *= 128; assert(++digits <= 4); } while (byte & 128);
    assert(i + length <= data.size()); i += length;
    packets.emplace_back(data.begin() + start, data.begin() + i);
  }
  client.socket->output.clear(); return packets;
}
static std::vector<uint8_t> connectPacket(const std::string &clientId, const std::string &user, const std::string &password) {
  std::vector<uint8_t> body; putString(body, "MQTT"); body.push_back(4); body.push_back(0xC2); putU16(body, 30);
  putString(body, clientId); putString(body, user); putString(body, password); return frame(0x10, body);
}
static std::vector<uint8_t> subscribePacket(uint16_t id, const std::string &topic, uint8_t qos = 0) {
  std::vector<uint8_t> body; putU16(body, id); putString(body, topic); body.push_back(qos); return frame(0x82, body);
}
static std::vector<uint8_t> publishPacket(const std::string &topic, const std::string &value, bool retain) {
  std::vector<uint8_t> body; putString(body, topic); body.insert(body.end(), value.begin(), value.end());
  return frame(static_cast<uint8_t>(0x30 | (retain ? 1 : 0)), body);
}
static void assertConnack(const std::vector<uint8_t> &packet, uint8_t returnCode) {
  assert(packet.size() == 4 && packet[0] == 0x20 && packet[1] == 2 && packet[2] == 0 && packet[3] == returnCode);
}
static void assertPublish(const std::vector<uint8_t> &packet, const std::string &topic, const std::string &value, bool retain) {
  assert(packet.size() >= 4 && packet[0] == (retain ? 0x31 : 0x30));
  const size_t topicLength = (static_cast<size_t>(packet[2]) << 8) | packet[3];
  assert(topicLength == topic.size());
  assert(std::string(packet.begin() + 4, packet.begin() + 4 + topicLength) == topic);
  assert(std::string(packet.begin() + 4 + topicLength, packet.end()) == value);
}

int main() {
  Broker broker; Observation observed;
  assert(broker.begin("panel-user", "panel-pass"));
  assert(broker.setClientLimit(2));
  assert(!broker.setClientLimit(0) && !broker.setClientLimit(3));
  broker.onPublish(onPublish, &observed); broker.onSubscribe(onSubscribe, &observed);

  FakeClient subscriber; assert(broker.addClient(subscriber));
  auto connect = connectPacket("subscriber", "panel-user", "panel-pass");
  append(subscriber, std::vector<uint8_t>(connect.begin(), connect.begin() + 5));
  broker.poll(); assert(subscriber.socket->output.empty()); // fragmented fixed header/remaining length/body
  append(subscriber, std::vector<uint8_t>(connect.begin() + 5, connect.end()));
  broker.poll(); auto response = drainFrames(subscriber); assert(response.size() == 1); assertConnack(response[0], 0);
  assert(broker.connectedClients() == 1);

  append(subscriber, subscribePacket(1, "panel/level")); broker.poll(); response = drainFrames(subscriber);
  assert(response.size() == 1 && response[0][0] == 0x90 && response[0].back() == 0);
  assert(observed.subscribed == 1 && observed.topic == "panel/level");

  FakeClient wrongAuth; assert(broker.addClient(wrongAuth));
  append(wrongAuth, connectPacket("bad", "wrong", "wrong")); broker.poll(); response = drainFrames(wrongAuth);
  assert(response.size() == 1); assertConnack(response[0], 5); assert(!wrongAuth.connected());
  assert(broker.connectedClients() == 1);

  FakeClient publisher; assert(broker.addClient(publisher));
  append(publisher, connectPacket("publisher", "panel-user", "panel-pass")); broker.poll(); response = drainFrames(publisher);
  assert(response.size() == 1); assertConnack(response[0], 0);
  append(publisher, publishPacket("panel/level", "41", true)); broker.poll(); response = drainFrames(subscriber);
  assert(response.size() == 1); assertPublish(response[0], "panel/level", "41", false);
  assert(observed.published == 1 && observed.topic == "panel/level" && observed.payload == "41" && observed.retained);

  append(publisher, publishPacket("panel/level", "42", true)); broker.poll(); response = drainFrames(subscriber);
  assert(response.size() == 1); assertPublish(response[0], "panel/level", "42", false);
  append(subscriber, frame(0xE0, {})); broker.poll(); assert(!subscriber.connected());
  assert(broker.connectedClients() == 1);

  FakeClient reconnected; assert(broker.addClient(reconnected));
  append(reconnected, connectPacket("reconnected", "panel-user", "panel-pass"));
  append(reconnected, subscribePacket(2, "panel/level", 1)); broker.poll(); response = drainFrames(reconnected);
  assert(response.size() == 3); assertConnack(response[0], 0);
  assert(response[1][0] == 0x90 && response[2][0] == 0x31);
  assertPublish(response[2], "panel/level", "42", true);
  assert(observed.subscribed == 2);

  append(publisher, publishPacket("panel/level", "", true)); broker.poll(); response = drainFrames(reconnected);
  assert(response.size() == 1); assertPublish(response[0], "panel/level", "", false);
  assert(broker.connectedClients() == 2);
  FakeClient overLimit; assert(!broker.addClient(overLimit));

  publisher.socket->open = false; broker.poll(); assert(broker.connectedClients() == 1);
  assert(broker.addClient(overLimit)); // abrupt TCP close releases a slot
  append(overLimit, connectPacket("slot-reuse", "panel-user", "panel-pass")); broker.poll(); response = drainFrames(overLimit);
  assert(response.size() == 1); assertConnack(response[0], 0);

  append(overLimit, publishPacket("panel/level", "43", false)); // QoS 0 header; normal publish remains accepted
  broker.poll(); response = drainFrames(reconnected); assert(response.size() == 1); assertPublish(response[0], "panel/level", "43", false);
  std::vector<uint8_t> q1Body; putString(q1Body, "panel/level"); putU16(q1Body, 9); q1Body.push_back('4');
  append(overLimit, frame(0x32, q1Body)); broker.poll(); response = drainFrames(overLimit);
  assert(response.size() == 1 && response[0][0] == 0x40); // inbound QoS 1 is acknowledged
  response = drainFrames(reconnected); assert(response.size() == 1 && response[0][0] == 0x32);
  const size_t topicLength = (static_cast<size_t>(response[0][2]) << 8) | response[0][3];
  const uint16_t outgoingId = static_cast<uint16_t>((response[0][4 + topicLength] << 8) | response[0][5 + topicLength]);
  std::vector<uint8_t> outgoingAck; putU16(outgoingAck, outgoingId);
  append(reconnected, frame(0x40, outgoingAck)); broker.poll(); drainFrames(reconnected);
  append(overLimit, frame(0xE0, {})); broker.poll(); assert(!overLimit.connected());
  assert(broker.connectedClients() == 1);

  FakeClient fresh; assert(broker.addClient(fresh));
  append(fresh, connectPacket("fresh", "panel-user", "panel-pass")); broker.poll(); response = drainFrames(fresh);
  assert(response.size() == 1); assertConnack(response[0], 0);
  append(fresh, subscribePacket(3, "panel/+")); broker.poll(); response = drainFrames(fresh);
  assert(response.size() == 1 && response[0][0] == 0x90 && response[0].back() == 0);
  append(fresh, frame(0xE0, {})); broker.poll(); assert(!fresh.connected());

  // Malformed/oversized MQTT frames are closed without consuming another slot.
  FakeClient malformedFlags; assert(broker.addClient(malformedFlags));
  append(malformedFlags, connectPacket("flags", "panel-user", "panel-pass")); broker.poll();
  response = drainFrames(malformedFlags); assert(response.size() == 1); assertConnack(response[0], 0);
  append(malformedFlags, frame(0x33, std::vector<uint8_t>{0, 1, 'x'})); broker.poll();
  assert(!malformedFlags.connected());

  FakeClient oversized; assert(broker.addClient(oversized));
  append(oversized, connectPacket("oversized", "panel-user", "panel-pass")); broker.poll();
  response = drainFrames(oversized); assert(response.size() == 1); assertConnack(response[0], 0);
  append(oversized, std::vector<uint8_t>{0x30, 0xFF, 0x7F}); broker.poll();
  assert(!oversized.connected()); // Remaining Length exceeds the configured packet bound.

  FakeClient malformedLength; assert(broker.addClient(malformedLength));
  append(malformedLength, std::vector<uint8_t>{0x10, 0x80, 0x80, 0x80, 0x80, 0x00}); broker.poll();
  assert(!malformedLength.connected()); // Remaining Length cannot use more than four bytes.

  std::cout << "PASS dev23 broker engine: fragmented CONNECT, auth, QoS0/1 pub/sub, retained reconnect/delete, client caps, disconnect slot reuse, wildcard rejection, malformed frame bounds\n";
  return 0;
}
