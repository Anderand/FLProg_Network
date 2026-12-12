/*
 * FLProg_Network dev.23 — cooperative MQTT broker service example.
 *
 * Configure an existing Wi-Fi network and connect an external MQTT 3.1.1
 * client to the panel's station IP on port 1883. QoS 0/1/2 and +/# filters are supported.
 * This service is optional: projects that do not instantiate it don't link
 * the broker engine.
 */
#include <flprogNetwork.h>
#include <service/flprogNetworkMqttBroker.h>

const char *WIFI_SSID = "YOUR_WIFI_SSID";
const char *WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char *MQTT_USERNAME = "panel-user";
const char *MQTT_PASSWORD = "change-me";
const char *TOPIC_COMMAND = "flprog/panel/led/set";
const char *TOPIC_STATE = "flprog/panel/led/state";

FLProgOnBoardWifiInterface network;
FLProgNetworkMqttBroker mqttBroker;
bool ledState = false;
uint32_t lastStatusAt = 0;

void onBrokerMessage(const char *topic, const uint8_t *payload,
                     size_t length, bool retained, void *)
{
    if (strcmp(topic, TOPIC_COMMAND) != 0 || length == 0) return;
    if (length == 1 && payload[0] == '1') ledState = true;
    else if (length == 1 && payload[0] == '0') ledState = false;
    else return;
    const char *state = ledState ? "1" : "0";
    (void)mqttBroker.publish(TOPIC_STATE, state, true);
    Serial.printf("MQTT command received (retained=%u), state=%s\n",
                  retained ? 1U : 0U, state);
}

void setup()
{
    Serial.begin(115200);
    network.setClientSsid(WIFI_SSID);
    network.setClientPassword(WIFI_PASSWORD);
    network.clientOn();

    if (!mqttBroker.setCredentials(MQTT_USERNAME, MQTT_PASSWORD) ||
        !mqttBroker.begin(network, 1883, 0, 4))
    {
        Serial.printf("MQTT broker start failed, error=%u\n", mqttBroker.error());
        return;
    }
    mqttBroker.setMessageCallback(onBrokerMessage);
    (void)mqttBroker.publish(TOPIC_STATE, "0", true);
}

void loop()
{
    network.pool();
    if ((uint32_t)(millis() - lastStatusAt) >= 3000UL)
    {
        lastStatusAt = millis();
        Serial.printf("WiFi=%u MQTT broker listening=%u clients=%u/%u\n",
                      network.clientIsReady() ? 1U : 0U,
                      mqttBroker.listening() ? 1U : 0U,
                      mqttBroker.connectedClients(), mqttBroker.maxClients());
        Serial.printf("MQTT subscriber delivery drops=%lu\n",
                      (unsigned long)mqttBroker.liveDeliveryDrops());
    }
}
