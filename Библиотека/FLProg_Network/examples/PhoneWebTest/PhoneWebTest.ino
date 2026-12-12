/*
 * FLProg_Network dev.28 phone acceptance test for ESP32-C3 / ESP32-S3.
 * SoftAP only; no Serial, external network, GPIO or filesystem access.
 */
#include <flprogNetwork.h>
#include <service/flprogNetworkHttpServer.h>
#include <WiFi.h>
#include <stdio.h>

static const char TEST_SSID[] = "FLProg-Test-28";
static const char TEST_PASSWORD[] = "Flprog28Check";
static const IPAddress TEST_IP(192, 168, 4, 1);
static const IPAddress TEST_SUBNET(255, 255, 255, 0);

FLProgNetworkInterface network;
FLProgNetworkHttpServer server;

static bool pageRouteOk = false;
static bool statusRouteOk = false;
static bool webSocketRouteOk = false;
static bool serverBeginOk = false;
static uint32_t webSocketConnects = 0;
static uint32_t webSocketDisconnects = 0;
static uint32_t textMessagesReceived = 0;
static uint32_t echoQueueFailures = 0;
static uint16_t lastTextBytes = 0;
static uint32_t faviconRequests = 0;

static const char PAGE[] =
R"HTML(<!doctype html><html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><link rel="icon" href="data:,"><title>Проверка FLProg</title><style>body{font:16px system-ui;background:#eef3f8;color:#182638;margin:0;padding:18px}main{max-width:560px;margin:auto;background:white;padding:20px;border-radius:16px;box-shadow:0 6px 24px #18324a20}h1{font-size:22px;margin:0 0 8px}button{font:inherit;padding:12px 18px;border:0;border-radius:10px;background:#1769aa;color:white}button:disabled{opacity:.55}#state{font-weight:700}.tag{float:right;background:#1769aa;color:white;border-radius:7px;padding:3px 8px}pre{white-space:pre-wrap;background:#f4f7fa;padding:12px;border-radius:10px;min-height:130px}</style></head><body><main><span class="tag">R2</span><h1>FLProg · тест сети</h1><p>Версия: <b id="v">)HTML"
FLPROG_NETWORK_VERSION_STRING
R"HTML(</b></p><p id="state">Ожидание запуска…</p><button id="again" disabled>Повторить тест</button><pre id="out"></pre></main><script>
const $=id=>document.getElementById(id),out=$('out'),btn=$('again'),checks=Array(9).fill(null);let busy=false,heap='—',firstFailureAt=0;
function log(s){out.textContent+=s+'\n'}function mark(i,state,s){checks[i-1]=state;log((state==='pass'?'✓ ':state==='fail'?'✗ ':'· ')+s+(state==='skip'?' [ПРОПУСК]':''))}
function openWs(){return new Promise((ok,no)=>{let w;try{w=new WebSocket('ws://'+location.host+'/ws')}catch(e){no(e);return}let settled=false,t=setTimeout(()=>{if(!settled){settled=true;try{w.close()}catch(_){}no(Error('таймаут WS'))}},6000);w.onopen=()=>{if(!settled){settled=true;clearTimeout(t);ok(w)}};w.onerror=()=>{if(!settled){settled=true;clearTimeout(t);no(Error('ошибка WS'))}}})}
function echo(w,m){return new Promise((ok,no)=>{let done=false,t=setTimeout(()=>{if(!done){done=true;no(Error('нет эха'))}},5000);w.onmessage=e=>{if(done)return;done=true;clearTimeout(t);e.data===m?ok():no(Error('эхо не совпало'))};try{w.send(m)}catch(e){clearTimeout(t);done=true;no(e)}})}
function closeWs(w){return new Promise(ok=>{if(!w||w.readyState===3){ok(true);return}let done=false,t=setTimeout(()=>{if(!done){done=true;ok(false)}},2500);w.addEventListener('close',()=>{if(!done){done=true;clearTimeout(t);ok(true)}},{once:true});try{w.close()}catch(_){if(!done){done=true;clearTimeout(t);ok(false)}}})}
function diagnostic(d,delay){if(!d){log('Диагностика /status: ответа нет · ожидание '+delay+' мс');return}log('Диагностика /status за '+delay+' мс: TCP '+d.tcpAccept+'/'+d.tcpReject+' принято/отказано; WS '+d.wsAccepted+'; badRequest '+d.badRequest+'; httpErr '+d.httpErr+'; запросы '+d.requests+'; favicon '+d.favicon+'; heap '+d.heap+' байт')}
async function checkHttpStatus(i,concurrent){let t=performance.now(),c=new AbortController(),timer=setTimeout(()=>c.abort(),5000);try{let r=await fetch('/status?n='+i+'&r='+Date.now(),{cache:'no-store',signal:c.signal}),d=await r.json(),ms=Math.round(performance.now()-t);heap=Number.isFinite(Number(d.heap))?String(d.heap):'неизвестно';if(i===1){$('v').textContent=d.version||'неизвестна';log('Точка доступа: '+(d.ip||'?'));if(firstFailureAt)diagnostic(d,Math.round(performance.now()-firstFailureAt))}let wUp=concurrent&&window.firstWs&&window.firstWs.readyState===1,ok=r.ok&&d.ap&&d.ip==='192.168.4.1'&&d.listen&&d.clients<=2&&d.begin&&d.routes[0]&&d.routes[1]&&d.routes[2];mark(i+2,ok&&wUp?'pass':!ok?'fail':'skip','HTTP /status '+i+' · '+ms+' мс · heap '+heap+' · '+(wUp?'WS открыт':'HTTP выполнен, WS не открыт'));if(!ok&&i===1&&!firstFailureAt){firstFailureAt=performance.now();diagnostic(d,0)}return ok}catch(e){let ms=Math.round(performance.now()-t);if(i===1&&!firstFailureAt)firstFailureAt=performance.now();mark(i+2,'fail','HTTP /status '+i+' · '+ms+' мс · '+(e.name==='AbortError'?'таймаут':e.message));if(i===1)diagnostic(null,ms);return false}finally{clearTimeout(timer)}}
async function run(){if(busy)return;busy=true;btn.disabled=true;checks.fill(null);heap='—';firstFailureAt=0;window.firstWs=null;out.textContent='';$('state').textContent='Проверка…';let w=null,w2=null,t=performance.now();try{w=await openWs();window.firstWs=w;mark(1,'pass','Первый WS открыт · '+Math.round(performance.now()-t)+' мс')}catch(e){firstFailureAt=performance.now();mark(1,'fail','Первый WS не открыт · '+e.message+' · '+Math.round(performance.now()-t)+' мс')}
if(w){t=performance.now();try{await echo(w,'FLP28-'+Date.now());mark(2,'pass','Эхо первого WS · '+Math.round(performance.now()-t)+' мс')}catch(e){if(!firstFailureAt)firstFailureAt=performance.now();mark(2,'fail','Эхо первого WS · '+e.message)}}else mark(2,'skip','Эхо первого WS недоступно')
for(let i=1;i<=5;i++)await checkHttpStatus(i,!!w);
if(w){mark(8,await closeWs(w)?'pass':'fail','Закрытие первого WS')}else mark(8,'skip','Закрытие первого WS: соединения не было');
t=performance.now();try{w2=await openWs();await echo(w2,'FLP28-RE-'+Date.now());let closed=await closeWs(w2);w2=null;if(!closed)throw Error('нет события закрытия');mark(9,'pass','Повторный WS, эхо и закрытие · '+Math.round(performance.now()-t)+' мс')}catch(e){if(w2)await closeWs(w2);mark(9,'fail','Повторный WS · '+e.message)}
let pass=checks.filter(x=>x==='pass').length,fail=checks.filter(x=>x==='fail').length,skip=checks.filter(x=>x==='skip').length;$('state').textContent=fail===0&&skip===0?'РЕЗУЛЬТАТ: УСПЕХ':'РЕЗУЛЬТАТ: ЕСТЬ ОШИБКИ';log('Итог: '+pass+'/9 · ошибок '+fail+' · пропусков '+skip+' · heap '+heap+' байт');busy=false;btn.disabled=false}
btn.onclick=run;window.addEventListener('load',run,{once:true});</script></body></html>)HTML";

// PAGE is larger than the 2048-byte response queue.
// Stream it from immutable flash; the bounded queue retains only the HTTP header.
static_assert(sizeof(PAGE) - 1 <= UINT32_MAX, "Page length must fit sendStreamProgmem");
static_assert(FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES >= 320,
              "HTTP response buffer must fit the streaming response header");

static void onPage(FLProgNetworkHttpServer *http)
{
    (void)http->sendStreamProgmem(200, "text/html; charset=utf-8",
                                  PAGE, (uint32_t)(sizeof(PAGE) - 1), nullptr, false);
}

static void onStatus(FLProgNetworkHttpServer *http)
{
    const String ip = network.accessPointIPString();
    char body[512];
    FLProgNetworkTcpServer *tcp = server.tcpServer();
    const int length = snprintf(body, sizeof(body),
        "{\"version\":\"%s\",\"ap\":%s,\"ip\":\"%s\",\"heap\":%lu,\"clients\":%u,\"listen\":%s,\"begin\":%s,\"routes\":[%s,%s,%s],\"apErr\":%u,\"regErr\":%u,\"httpErr\":%u,\"http\":%lu,\"overflow\":%lu,\"ws\":[%lu,%lu,%lu,%lu,%u],\"tcpAccept\":%lu,\"tcpReject\":%lu,\"wsAccepted\":%lu,\"badRequest\":%lu,\"requests\":%lu,\"favicon\":%lu}",
        FLPROG_NETWORK_VERSION_STRING,
        network.accessPointIsReady() ? "true" : "false", ip.c_str(),
        (unsigned long)ESP.getFreeHeap(), (unsigned)server.clientCount(),
        server.listening() ? "true" : "false", serverBeginOk ? "true" : "false",
        pageRouteOk ? "true" : "false", statusRouteOk ? "true" : "false",
        webSocketRouteOk ? "true" : "false", (unsigned)network.accessPointLastError(),
        (unsigned)server.registrationError(), (unsigned)server.error(),
        (unsigned long)server.requestCount(),
        (unsigned long)server.responseOverflowCount(),
        (unsigned long)webSocketConnects, (unsigned long)webSocketDisconnects,
        (unsigned long)textMessagesReceived, (unsigned long)echoQueueFailures,
        (unsigned)lastTextBytes,
        (unsigned long)(tcp ? tcp->acceptCount() : 0),
        (unsigned long)(tcp ? tcp->rejectCount() : 0),
        (unsigned long)webSocketConnects,
        (unsigned long)server.badRequestCount(),
        (unsigned long)server.requestCount(),
        (unsigned long)faviconRequests);
    if (length < 0 || (size_t)length >= sizeof(body))
    {
        (void)http->send(500, "text/plain; charset=utf-8", "status response overflow");
        return;
    }
    (void)http->send(200, "application/json; charset=utf-8", body);
}

static void onNotFound(FLProgNetworkHttpServer *http)
{
    if (http->uri() == "/favicon.ico")
    {
        ++faviconRequests;
    }
    char body[160];
    snprintf(body, sizeof(body),
        "404 route; registration page/status/ws=%u/%u/%u; regError=%u; begin=%u; httpError=%u",
        (unsigned)pageRouteOk, (unsigned)statusRouteOk, (unsigned)webSocketRouteOk,
        (unsigned)server.registrationError(), (unsigned)serverBeginOk, (unsigned)server.error());
    (void)http->send(404, "text/plain; charset=utf-8", body);
}

static void onWebSocket(FLProgNetworkHttpServer *http, uint32_t sessionId,
                        uint8_t event, const uint8_t *payload, uint16_t length)
{
    if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT)
    {
        ++webSocketConnects;
    }
    else if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT)
    {
        ++webSocketDisconnects;
    }
    else if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT)
    {
        ++textMessagesReceived;
        lastTextBytes = length;
        if (!http->sendWebSocketText(sessionId,
                reinterpret_cast<const char *>(payload), length))
        {
            ++echoQueueFailures;
        }
    }
}

void setup()
{
    // Keep STA disabled and prevent SoftAP configuration writes to NVS.
    WiFi.persistent(false);
    network.setAutoConnect(false);
    network.networkMode(FLPROG_NETWORK_MODE_WIFI);
    network.clientOff();
    network.workMode(true);
    network.setAccessPointSsid(TEST_SSID);
    network.setAccessPointPassword(TEST_PASSWORD);
    network.setAccessPointMaxClients(2);
    network.setAccessPointIP(TEST_IP);
    network.setAccessPointGateway(TEST_IP);
    network.setAccessPointSubnet(TEST_SUBNET);
    network.accessPointOn();

    server.setBrowserHeaderCompatibility(true);
    pageRouteOk = server.addHandler("/", onPage);
    statusRouteOk = server.addHandler("/status", onStatus);
    webSocketRouteOk = server.addWebSocketHandler("/ws", onWebSocket);
    server.add404Page(onNotFound);
    serverBeginOk = server.begin(network, 80, FLPROG_NETWORK_ROUTE_WIFI_AP, 2);
}

void loop()
{
    network.pool();
}
