#include <flprogNetwork.h>
#include <service/flprogNetworkMqttBroker.h>

FLProgOnBoardWifiInterface network;
FLProgNetworkMqttBroker broker;

void onMessageEx(const char *, const uint8_t *, size_t length, uint8_t qos,
                 bool retained, void *)
{
    if (qos <= 2 && length > 0) (void)broker.publishQos("qa/echo", (const uint8_t *)"ok", 2, qos, retained);
}

void setup()
{
    network.setClientSsid("ssid");
    network.setClientPassword("password");
    network.clientOn();
    (void)broker.setCredentials("user", "password");
    broker.setMessageCallbackEx(onMessageEx);
    (void)broker.begin(network, 1883, 0, 4);
    (void)broker.publishQos("qa/start", (const uint8_t *)"ready", 5, 2, true);
}

void loop()
{
    network.pool();
}
