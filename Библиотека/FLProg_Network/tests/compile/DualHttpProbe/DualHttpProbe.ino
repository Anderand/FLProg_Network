// Compile-only ESP32-S3 probe for one HTTP/WebSocket handler set shared by
// separate Wi-Fi and W5500 network objects. No credentials or board wiring
// are supplied; this sketch is not intended to be uploaded or run as-is.
#include <flprogNetwork.h>
#include <service/flprogNetworkHttpServer.h>

FLProgNetworkInterface wifiNetwork;
FLProgNetworkInterface w5500Network;

// Same port makes the second generated-style server a lightweight follower.
// The first object owns all HTTP and WebSocket handlers and parser contexts.
FLProgNetworkHttpServer wifiWeb(&wifiNetwork, 80);
FLProgNetworkHttpServer ethernetWeb(&w5500Network, 80);

void onHttp(FLProgNetworkHttpServer *server)
{
    server->send(200, "text/plain", "ready");
}

void onWebSocket(FLProgNetworkHttpServer *server, uint32_t sessionId,
                 uint8_t event, const uint8_t *payload, uint16_t length)
{
    if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT)
        (void)server->sendWebSocketText(sessionId,
            reinterpret_cast<const char *>(payload), length);
}

void setup()
{
    wifiNetwork.networkMode(FLPROG_NETWORK_MODE_WIFI);
    wifiNetwork.setClientSsid("COMPILE_ONLY_SSID");
    wifiNetwork.setClientPassword("COMPILE_ONLY_PASSWORD");
    wifiNetwork.workMode(true);
    wifiNetwork.clientOn();

    w5500Network.networkMode(FLPROG_NETWORK_MODE_ETHERNET);
    w5500Network.wiznetMode(true);
    w5500Network.rmiiMode(false);
    w5500Network.dhcpMode(true);
    w5500Network.workMode(true);
    w5500Network.connect();

    wifiWeb.setBrowserHeaderCompatibility(true);
    (void)wifiWeb.addHandler("/", onHttp);
    (void)wifiWeb.addWebSocketHandler("/ws", onWebSocket);
}

void loop()
{
    wifiNetwork.pool();
    w5500Network.pool();
    wifiWeb.pool();
    // The follower is not a second HTTP service; its pool() only attaches its
    // ready route to the master, whose TCP listeners share one handler table.
    ethernetWeb.pool();
}
