// Example only: W5500 is preferred, Wi-Fi STA is fallback. Configure your
// board pins and private network credentials before using it.
#include <flprogNetwork.h>
#include <service/flprogNetworkMqttClient.h>
#include <service/flprogNetworkNtp.h>
#include "MqttNtpFailoverRuntime.h"

static const int W5500_CS_PIN = 5; // Replace with the board's actual CS.
static const char WIFI_SSID[] = "replace-with-ssid";
static const char WIFI_PASSWORD[] = "replace-with-password";
static const char MQTT_HOST[] = "replace-with-broker-host";
static const char MQTT_CLIENT_ID[] = "flprog-outbound-client";

FLProgWiznetInterface W5500Network(W5500_CS_PIN);
FLProgOnBoardWifiInterface StaNetwork;
FLProgNetworkMqttClient MqttClient;
FLProgNetworkNtp NtpClient;
MqttNtpFailoverRuntime Failover(W5500Network, StaNetwork, MqttClient, NtpClient,
                                600U, 3000U, 5000U);

void setup()
{
    W5500Network.setDhcp();
    W5500Network.begin();
    StaNetwork.setClientSsid(String(WIFI_SSID));
    StaNetwork.setClientPassword(String(WIFI_PASSWORD));
    StaNetwork.clientOn(); // STA only; no SoftAP is configured or started.
    MqttClient.setBroker(MQTT_HOST);
    MqttClient.setPort(1883);
    MqttClient.setClientId(MQTT_CLIENT_ID);
    MqttClient.setAutoReconnect(true);
    NtpClient.setServer("pool.ntp.org");
    NtpClient.setRequestPeriod(3600U);
    NtpClient.setTimeout(15000U);
}

void loop()
{
    W5500Network.pool();
    StaNetwork.pool();
    (void)Failover.update(millis());
}
