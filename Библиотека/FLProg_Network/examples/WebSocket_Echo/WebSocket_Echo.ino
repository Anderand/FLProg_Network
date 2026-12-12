/*
 * FLProg_Network dev.28 R2 — HTTP page and same-port WebSocket echo example.
 *
 * Set local Wi-Fi credentials, find the panel's DHCP address, open it in a browser, and
 * use the page to send text. Replace the placeholder SSID and password below.
 */
#include <flprogNetwork.h>
#include <service/flprogNetworkHttpServer.h>

const char *WIFI_SSID = "YOUR_WIFI_SSID";
const char *WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

FLProgOnBoardWifiInterface network;
FLProgNetworkHttpServer server;

static const char PAGE[] = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><link rel="icon" href="data:,"><title>FLProg WebSocket echo</title><style>body{font:16px sans-serif;max-width:640px;margin:24px auto;padding:0 16px}input,button{font:inherit;padding:10px}pre{white-space:pre-wrap}</style></head><body><h1>WebSocket echo</h1><p id="status">Connecting...</p><button id="reconnect" disabled>Reconnect</button><input id="message" value="Hello from browser"><button id="send" disabled>Send</button><pre id="log"></pre><script>
const status=document.getElementById('status'),log=document.getElementById('log'),sendButton=document.getElementById('send'),reconnectButton=document.getElementById('reconnect');let socket=null;
function connect(){if(socket&&(socket.readyState===WebSocket.CONNECTING||socket.readyState===WebSocket.OPEN))return;reconnectButton.disabled=true;sendButton.disabled=true;status.textContent='Connecting...';try{socket=new WebSocket('ws://'+location.host+'/ws')}catch(error){status.textContent='WebSocket error: '+error.message;reconnectButton.disabled=false;return}socket.onopen=()=>{status.textContent='Connected';sendButton.disabled=false;reconnectButton.disabled=true};socket.onclose=()=>{status.textContent='Disconnected';sendButton.disabled=true;reconnectButton.disabled=false};socket.onerror=()=>status.textContent='WebSocket error';socket.onmessage=event=>{log.textContent+=(typeof event.data==='string'?'Echo: '+event.data:'Binary echo received')+'\n'}}
sendButton.onclick=()=>{if(socket&&socket.readyState===WebSocket.OPEN)socket.send(document.getElementById('message').value)};reconnectButton.onclick=connect;window.addEventListener('load',connect,{once:true});
</script></body></html>)HTML";

static_assert(FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES > 250U,
              "HTTP response buffer must leave room for headers");
static_assert(sizeof(PAGE) - 1U <= FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES - 224U,
              "WebSocket example page must leave at least 224 bytes for HTTP headers");

void onPage(FLProgNetworkHttpServer *http)
{
    http->send(200, "text/html; charset=utf-8", PAGE);
}

void onWebSocket(FLProgNetworkHttpServer *http, uint32_t sessionId,
                 uint8_t event, const uint8_t *payload, uint16_t length)
{
    if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT)
    {
        (void)http->sendWebSocketText(sessionId,
            reinterpret_cast<const char *>(payload), length);
    }
    else if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_BINARY)
    {
        (void)http->sendWebSocketBinary(sessionId, payload, length);
    }
}

void setup()
{
    Serial.begin(115200);
    network.setClientSsid(WIFI_SSID);
    network.setClientPassword(WIFI_PASSWORD);
    network.clientOn();

    server.setBrowserHeaderCompatibility(true);
    if (!server.addHandler("/", onPage))
    {
        Serial.printf("HTTP route registration failed, error=%u\n", server.registrationError());
        return;
    }
    if (!server.addWebSocketHandler("/ws", onWebSocket))
    {
        Serial.printf("WebSocket route registration failed, error=%u\n", server.registrationError());
        return;
    }
    if (!server.begin(network, 80, 0, 2))
    {
        Serial.printf("HTTP/WebSocket start failed, error=%u\n", server.error());
    }
}

void loop()
{
    network.pool();
}
