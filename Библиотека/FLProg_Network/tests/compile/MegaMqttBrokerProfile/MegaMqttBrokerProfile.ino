// Compile-only AVR profile probe. Copy/symlink FLProg_Network into the CLI
// libraries folder and build for arduino:avr:mega; do not upload this sketch.
#include <flprogNetwork.h>
#include <service/flprogNetworkMqttBroker.h>

FLProgNetworkInterface network;
FLProgNetworkMqttBroker broker;

void setup()
{
    (void)broker.setCredentials("qa", "qa-pass");
    (void)broker.begin(network, 1883, 0, FLPROG_MQTT_BROKER_MAX_CLIENTS);
}

void loop()
{
    network.pool();
}
