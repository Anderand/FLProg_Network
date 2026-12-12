#include <flprogNetwork.h>
#include <service/flprogNetworkHttpServer.h>

FLProgOnBoardWifiInterface network;
FLProgNetworkHttpServer server;

void onRoot(FLProgNetworkHttpServer *http)
{
    http->send(200, "text/plain", "HTTP only");
}

void setup()
{
    if (!server.addHandler("/", onRoot)) return;
    server.begin(network, 80, FLPROG_NETWORK_ROUTE_DEFAULT, 1);
}

void loop()
{
    network.pool();
}
