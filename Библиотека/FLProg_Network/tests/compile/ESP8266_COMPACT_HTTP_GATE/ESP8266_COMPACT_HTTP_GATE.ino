#define FLPROG_NETWORK_ESP8266_COMPACT_HTTP 1
#include <flprogNetwork.h>

FLProgNetworkInterface network;
FLProgNetworkHttpServer httpServer(&network, 80);

void setup()
{
    network.clientMode(false);
    network.wiznetMode(false);
}

void loop()
{
    network.pool();
    httpServer.pool();
}
