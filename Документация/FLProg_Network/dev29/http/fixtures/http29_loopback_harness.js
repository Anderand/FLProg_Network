'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const { once } = require('node:events');
const crypto = require('node:crypto');
const http = require('node:http');
const net = require('node:net');
const WebSocket = globalThis.WebSocket;
let debugServerLog = '';
const hostDir = process.env.FLPROG_HTTP_LOOPBACK_BUILD_DIR || __dirname;
const libRoot = process.env.FLPROG_HTTP_LOOPBACK_LIBRARY || path.resolve(__dirname, '..', '..', 'FLProg_Network');
const cppPath = path.join(libRoot, 'src', 'service', 'flprogNetworkHttpServer.cpp');
const source = fs.readFileSync(cppPath, 'utf8').replace(/\r/g, '');
const vsDevCmd = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat';
const clExe = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';
function extract(signature) {
  const at = source.indexOf(signature); if (at < 0) throw new Error(`Missing source method: ${signature}`);
  const open = source.indexOf('{', at); let depth = 0;
  for (let i = open; i < source.length; i++) { if (source[i] === '{') depth++; else if (source[i] === '}' && --depth === 0) return source.slice(at, i + 1); }
  throw new Error(`Unclosed source method: ${signature}`);
}
const signatures = [
  'bool wsTokenEquals(', 'bool wsHasToken(', 'int wsBase64Value(', 'bool wsValidKey(', 'void wsSha1(', 'void wsBase64Encode20(', 'bool wsValidUtf8(', 'bool wsValidCloseCode(',
  'bool FLProgNetworkHttpServer::equalsIgnoreCase(', 'void FLProgNetworkHttpServer::copyBounded(', 'bool FLProgNetworkHttpServer::parseUnsigned(', 'void FLProgNetworkHttpServer::resetContext(',
  'bool FLProgNetworkHttpServer::hasWebSocketHeader(', 'void FLProgNetworkHttpServer::notifyWebSocket(', 'void FLProgNetworkHttpServer::notifyWebSocketDisconnect(',
  'FLProgNetworkHttpServer::ClientContext *\nFLProgNetworkHttpServer::findWebSocketSession(', 'bool FLProgNetworkHttpServer::queueWebSocketFrame(', 'bool FLProgNetworkHttpServer::sendWebSocketText(', 'bool FLProgNetworkHttpServer::sendWebSocketBinary(',
  'void FLProgNetworkHttpServer::updateClient(', 'void FLProgNetworkHttpServer::processInput(', 'bool FLProgNetworkHttpServer::feedByte(', 'bool FLProgNetworkHttpServer::consumeLine(',
  'bool FLProgNetworkHttpServer::parseRequestLine(', 'bool FLProgNetworkHttpServer::parseHeaderLine(', 'bool FLProgNetworkHttpServer::acceptWebSocketUpgrade(', 'bool FLProgNetworkHttpServer::finishHeaders(',
  'void FLProgNetworkHttpServer::queueProtocolError(', 'void FLProgNetworkHttpServer::flushResponse(', 'bool FLProgNetworkHttpServer::consumeWebSocketByte(', 'bool FLProgNetworkHttpServer::finishWebSocketFrame(', 'void FLProgNetworkHttpServer::processWebSocket(',
  'bool FLProgNetworkHttpServer::appendResponse(', 'bool FLProgNetworkHttpServer::buildStructuredResponse(', 'const char *FLProgNetworkHttpServer::reasonPhrase('
];
const selected = signatures.map(extract);
const bySig = (sig) => selected.find((m) => m.startsWith(sig));
const helperCode = selected.slice(0, 8).join('\n');
const classMethods = selected.slice(8).join('\n');
const prelude = String.raw`
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>
#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Psapi.lib")
#define FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET 1
#define FLPROG_HTTP_SERVER_MAX_HEADERS 8
#define FLPROG_HTTP_SERVER_MAX_REQUEST_LINE 255U
#define FLPROG_HTTP_SERVER_MAX_HEADER_BYTES 2048U
#define FLPROG_HTTP_SERVER_MAX_BODY_BYTES 1024U
#define FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES 2048U
#define FLPROG_HTTP_SERVER_MAX_URI_LENGTH 191U
#define FLPROG_HTTP_SERVER_MAX_HOST_LENGTH 95U
#define FLPROG_HTTP_SERVER_MAX_HEADER_KEY_LENGTH 31U
#define FLPROG_HTTP_SERVER_MAX_HEADER_VALUE_LENGTH 127U
#define FLPROG_HTTP_SERVER_MAX_ARGUMENTS 8U
#define FLPROG_HTTP_SERVER_MAX_ARGUMENT_KEY_LENGTH 31U
#define FLPROG_HTTP_SERVER_MAX_ARGUMENT_VALUE_LENGTH 95U
#define FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES 256U
#define FLPROG_HTTP_SERVER_REQUEST_TIMEOUT_MS 10000UL
#define FLPROG_HTTP_SERVER_READ_BUDGET 256U
#define FLPROG_HTTP_SERVER_WRITE_BUDGET 64U
#define FLPROG_HTTP_SERVER_MAX_CLIENTS 2U
#define FLPROG_HTTP_SERVER_MAX_HANDLERS 32U
#define FLPROG_HTTP_SERVER_STATE_IDLE 0U
#define FLPROG_HTTP_SERVER_STATE_REQUEST_LINE 1U
#define FLPROG_HTTP_SERVER_STATE_HEADERS 2U
#define FLPROG_HTTP_SERVER_STATE_BODY 3U
#define FLPROG_HTTP_SERVER_STATE_SENDING 4U
#define FLPROG_HTTP_SERVER_STATE_WEBSOCKET 5U
#define FLPROG_HTTP_SERVER_STATE_CLOSING 6U
#define FLPROG_HTTP_SERVER_STATE_ERROR 7U
#define FLPROG_HTTP_SERVER_STATE_DISPATCH 8U
#define FLPROG_WEB_SERVER_UNKNOWN 0U
#define FLPROG_WEB_SERVER_GET 1U
#define FLPROG_HTTP_SERVER_EVENT_REQUEST 1U
#define FLPROG_HTTP_SERVER_EVENT_RESPONSE 2U
#define FLPROG_HTTP_SERVER_EVENT_BAD_REQUEST 4U
#define FLPROG_HTTP_SERVER_EVENT_NOT_FOUND 8U
#define FLPROG_HTTP_SERVER_EVENT_CLIENT_CLOSED 16U
#define FLPROG_HTTP_SERVER_EVENT_TIMEOUT 32U
#define FLPROG_HTTP_SERVER_EVENT_BODY_REJECTED 64U
#define FLPROG_HTTP_SERVER_ERROR_NONE 0U
#define FLPROG_HTTP_SERVER_ERROR_CONFIG 1U
#define FLPROG_HTTP_SERVER_ERROR_SERVICE_LIMIT 2U
#define FLPROG_HTTP_SERVER_ERROR_TCP_SERVER 3U
#define FLPROG_HTTP_SERVER_ERROR_TIMEOUT 4U
#define FLPROG_HTTP_SERVER_ERROR_BAD_HEADER 5U
#define FLPROG_HTTP_SERVER_ERROR_TOO_MANY_HEADERS 6U
#define FLPROG_HTTP_SERVER_ERROR_BAD_LENGTH 7U
#define FLPROG_HTTP_SERVER_ERROR_UNSUPPORTED_TRANSFER 8U
#define FLPROG_HTTP_SERVER_ERROR_REQUEST_LINE 9U
#define FLPROG_HTTP_SERVER_ERROR_LINE_TOO_LONG 10U
#define FLPROG_HTTP_SERVER_ERROR_HEADERS_TOO_LARGE 11U
#define FLPROG_HTTP_SERVER_ERROR_BODY_TOO_LARGE 12U
#define FLPROG_HTTP_SERVER_ERROR_RESPONSE_TOO_LARGE 13U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT 1U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT 2U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_BINARY 3U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT 4U
#define FLPROG_TRANSPORT_WIFI 1U
#define FLPROG_TRANSPORT_WIFI_AP 4U
#define WS_STATE_CONNECTED 2U
#define WS_STATE_CLOSING 3U
uint32_t millis() { return GetTickCount(); }
struct FLProgNetworkHttpServer;
using FLProgNetworkHttpServerCallback = void (*)(FLProgNetworkHttpServer *);
using FLProgNetworkWebSocketCallback = void (*)(FLProgNetworkHttpServer *, uint32_t, uint8_t, const uint8_t *, uint16_t);
struct FLProgNetworkHttpServerPair { char key[32]; char value[128]; };
struct FLProgNetworkHttpServerArgument { char key[32]; char value[96]; };
class FLProgNetworkTcpServerClient {
public:
  SOCKET sock = INVALID_SOCKET; bool stopped = false, closeRequested = false; uint32_t accepted = 0, rx = 0, tx = 0; uint16_t writeLimit = 13;
  bool active() { if (sock == INVALID_SOCKET || stopped) return false; char b; int n = recv(sock, &b, 1, MSG_PEEK); if (n == 0) { stop(); return false; } if (n == SOCKET_ERROR) { int e=WSAGetLastError(); if (e != WSAEWOULDBLOCK && e != WSAEINTR) { stop(); return false; } } return true; }
  int available() const { if (sock == INVALID_SOCKET || stopped) return 0; u_long c=0; if (ioctlsocket(sock,FIONREAD,&c)==SOCKET_ERROR) return 0; return static_cast<int>(c); }
  int read() { uint8_t b; int n=recv(sock,reinterpret_cast<char*>(&b),1,0); if(n!=1)return -1; ++rx; return b; }
  size_t write(const uint8_t *data,size_t length) { if(!active())return 0; int n=send(sock,reinterpret_cast<const char*>(data),static_cast<int>(std::min<size_t>(length,writeLimit)),0); if(n>0){tx+=static_cast<uint32_t>(n);return static_cast<size_t>(n);}return 0; }
  void stop(){closeRequested=true;}
  void transportPool(){if(closeRequested){if(sock!=INVALID_SOCKET){shutdown(sock,SD_SEND);closesocket(sock);sock=INVALID_SOCKET;}stopped=true;closeRequested=false;}}
  uint8_t transportId()const{return FLPROG_TRANSPORT_WIFI;}
  uint32_t acceptedAt()const{return accepted;} uint32_t rxBytes()const{return rx;} uint32_t txBytes()const{return tx;}
};
class FLProgNetworkHttpServer {
public:
 struct WebSocketScratch { uint8_t phase,headerStep,frameOpcode,messageOpcode,fin,fragmented,extLengthBytes,extLengthRead,maskRead,mask[4]; uint32_t frameLength,frameRead; uint16_t messageLength; uint8_t connectedNotified,disconnectNotified,closeAfterWrite; uint32_t sessionId; uint8_t controlPayload[125]; };
 struct ClientContext { using WebSocketScratch=FLProgNetworkHttpServer::WebSocketScratch; bool used; uint8_t state,error; uint32_t startedAt,lastActivityAt,observedRxBytes,observedTxBytes,observedAcceptedAt; uint8_t websocketUpgradePending; union { char line[256]; WebSocketScratch websocket; struct {const uint8_t*data;uint32_t length,offset;} flash; }; uint16_t lineLength; uint32_t headerBytes; uint8_t method; char methodName[16]; uint8_t httpMajor,httpMinor; char uri[192],host[96]; bool hostSeen,originSeen; FLProgNetworkHttpServerPair headers[8]; uint8_t headerCount; FLProgNetworkHttpServerArgument arguments[8]; uint8_t argumentCount; uint32_t contentLength; bool contentLengthSeen; uint32_t bodyReceived; char contentType[128]; uint8_t body[1025]; char response[2049]; uint16_t responseLength,responseOffset; bool responseOverflow; uint8_t responseStructured; };
 struct Handler { char uri[192]; uint8_t method; FLProgNetworkHttpServerCallback callback; };
 ClientContext _contexts[2]{}; ClientContext *_clients=_contexts; FLProgNetworkTcpServerClient *_socketClients[2]{}; uint8_t _clientCapacity=2,_maxClients=2;
 FLProgNetworkWebSocketCallback _webSocketCallback=nullptr; FLProgNetworkHttpServerCallback _notFoundCallback=nullptr; uint32_t _nextWebSocketSession=0;
 uint32_t _requestTimeoutMs=10000,_requestCount=0,_responseCount=0,_notFoundCount=0,_badRequestCount=0,_timeoutCount=0,_rejectedBodyCount=0,_responseOverflowCount=0;
 uint16_t _events=0,_readBudget=256,_writeBudget=64; uint8_t _error=0; int8_t _currentSlot=-1; bool _browserHeaderCompatibility=true,_legacyAutoStart=false; FLProgNetworkTcpServerClient *_legacyProcessingClient=nullptr;
 uint32_t _connects=0,_disconnects=0,_texts=0,_binaries=0; bool _legacyDirectResponse=false,_legacyDirectFailed=false; FLProgNetworkTcpServerClient *_legacyDirectClient=nullptr; uint32_t _legacyDirectBytes=0;
 uint8_t _webSocketCallbackDepth=0; bool _clearHandlersPending=false,_clearingHandlers=false,_deferredEndPending=false,_ending=false; std::string _savedValue;
 FLProgNetworkHttpServer(){for(auto &c:_contexts)resetContext(c,false);}
 void pump(){for(uint8_t i=0;i<2;i++){auto*c=_socketClients[i];auto&x=_contexts[i];if(c&&c->active()){if(!x.used||c->acceptedAt()!=x.observedAcceptedAt||c->rxBytes()<x.observedRxBytes||c->txBytes()<x.observedTxBytes){if(x.used)notifyWebSocketDisconnect(i,x);resetContext(x,true);x.observedAcceptedAt=c->acceptedAt();}updateClient(i,*c);x.observedRxBytes=c->rxBytes();x.observedTxBytes=c->txBytes();x.observedAcceptedAt=c->acceptedAt();}else if(x.used){notifyWebSocketDisconnect(i,x);resetContext(x,false);_events|=FLPROG_HTTP_SERVER_EVENT_CLIENT_CLOSED;}}}
 bool isWebSocketRoute(const char*uri)const{return _webSocketCallback&&std::strcmp(uri,"/ws")==0;}
 static bool equalsIgnoreCase(const char*,const char*); static void copyBounded(char*,size_t,const char*); static bool parseUnsigned(const char*,uint32_t&); static uint8_t getHttpMethodCode(const char*name){return name&&std::strcmp(name,"GET")==0?FLPROG_WEB_SERVER_GET:FLPROG_WEB_SERVER_UNKNOWN;} static const char*reasonPhrase(int);
 bool hasWebSocketHeader(const ClientContext&,uint8_t)const; void notifyWebSocket(uint32_t,uint8_t,const uint8_t*,uint16_t); void notifyWebSocketDisconnect(uint8_t,ClientContext&); ClientContext*findWebSocketSession(uint32_t); bool queueWebSocketFrame(ClientContext&,uint8_t,const uint8_t*,uint16_t); bool sendWebSocketText(uint32_t,const char*,uint16_t); bool sendWebSocketBinary(uint32_t,const uint8_t*,uint16_t);
 using RequestValidator=bool(*)(FLProgNetworkHttpServer*,const char*,const char*); RequestValidator _webSocketRequestValidator=nullptr; void clearHandlersNow(){}
 void updateClient(uint8_t,FLProgNetworkTcpServerClient&); void processInput(uint8_t,FLProgNetworkTcpServerClient&,ClientContext&); bool feedByte(uint8_t,ClientContext&,uint8_t); bool consumeLine(uint8_t,ClientContext&); bool parseRequestLine(ClientContext&); bool parseHeaderLine(ClientContext&); bool finishHeaders(uint8_t,ClientContext&); bool parseArguments(ClientContext&,const char*){return true;} bool acceptWebSocketUpgrade(uint8_t,ClientContext&); void dispatch(uint8_t,ClientContext&); void queueProtocolError(uint8_t,ClientContext&,int,uint8_t); void flushResponse(uint8_t,FLProgNetworkTcpServerClient&,ClientContext&); bool appendResponse(ClientContext&,const uint8_t*,size_t); bool buildStructuredResponse(ClientContext&,int,const char*,const char*,uint32_t,bool); bool consumeWebSocketByte(uint8_t,FLProgNetworkTcpServerClient&,ClientContext&,uint8_t); bool finishWebSocketFrame(uint8_t,FLProgNetworkTcpServerClient&,ClientContext&); void processWebSocket(uint8_t,FLProgNetworkTcpServerClient&,ClientContext&); void resetContext(ClientContext&,bool); bool appendResponseProgmem(ClientContext&c,const char*d,size_t n){return appendResponse(c,reinterpret_cast<const uint8_t*>(d),n);}
};
`;
const customDispatch = String.raw`
void FLProgNetworkHttpServer::dispatch(uint8_t slot,ClientContext&ctx){ctx.state=FLPROG_HTTP_SERVER_STATE_DISPATCH;++_requestCount;_currentSlot=static_cast<int8_t>(slot);char metrics[192];std::string dynamicBody;const char*body="not-found";int status=200;if(std::strcmp(ctx.uri,"/metrics")==0){std::snprintf(metrics,sizeof(metrics),"connect=%lu disconnect=%lu text=%lu binary=%lu requests=%lu",(unsigned long)_connects,(unsigned long)_disconnects,(unsigned long)_texts,(unsigned long)_binaries,(unsigned long)_requestCount);body=metrics;}else if(std::strcmp(ctx.uri,"/")==0)body="http-ok";else if(std::strncmp(ctx.uri,"/settings/save/",15)==0){_savedValue=ctx.uri+15;body="saved";}else if(std::strcmp(ctx.uri,"/page/a")==0||std::strcmp(ctx.uri,"/page/b")==0){dynamicBody=ctx.uri;dynamicBody.push_back('=');dynamicBody+=_savedValue;body=dynamicBody.c_str();}else{status=404;++_notFoundCount;}buildStructuredResponse(ctx,status,"text/plain",body,static_cast<uint32_t>(std::strlen(body)),false);_currentSlot=-1;ctx.lastActivityAt=millis();ctx.state=FLPROG_HTTP_SERVER_STATE_SENDING;}
`;
const harness = prelude + helperCode + classMethods + customDispatch + String.raw`
SOCKET openListener(uint16_t &port){SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s==INVALID_SOCKET)return INVALID_SOCKET;sockaddr_in a{};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=0;if(bind(s,reinterpret_cast<sockaddr*>(&a),sizeof(a))==SOCKET_ERROR||listen(s,8)==SOCKET_ERROR){closesocket(s);return INVALID_SOCKET;}int n=sizeof(a);getsockname(s,reinterpret_cast<sockaddr*>(&a),&n);port=ntohs(a.sin_port);u_long one=1;ioctlsocket(s,FIONBIO,&one);return s;}
void onWs(FLProgNetworkHttpServer*s,uint32_t id,uint8_t event,const uint8_t*data,uint16_t n){if(event==1)++s->_connects;else if(event==4)++s->_disconnects;else if(event==2){++s->_texts;s->sendWebSocketText(id,reinterpret_cast<const char*>(data),n);}else if(event==3){++s->_binaries;s->sendWebSocketBinary(id,data,n);}}
bool stopCommandReceived(){HANDLE h=GetStdHandle(STD_INPUT_HANDLE);DWORD available=0;if(h==INVALID_HANDLE_VALUE||!PeekNamedPipe(h,nullptr,0,nullptr,&available,nullptr)||available==0)return false;char value=0;DWORD read=0;return ReadFile(h,&value,1,&read,nullptr)&&read==1&&value=='x';}
int main(int argc,char**argv){WSADATA w{};if(WSAStartup(MAKEWORD(2,2),&w))return 2;const bool stress=argc>1&&std::strcmp(argv[1],"--stress")==0;const bool timeoutMode=argc>1&&std::strcmp(argv[1],"--timeout")==0;uint16_t port;SOCKET listener=openListener(port);if(listener==INVALID_SOCKET)return 3;FLProgNetworkHttpServer server;server._webSocketCallback=onWs;server._writeBudget=11;server._requestTimeoutMs=timeoutMode?300U:12000U;std::printf("PORT %u\n",port);std::fflush(stdout);uint32_t start=millis(),gen=0;const uint32_t runtimeMs=stress?240000U:(timeoutMode?15000U:28000U);while(static_cast<uint32_t>(millis()-start)<runtimeMs&&!stopCommandReceived()){for(int i=0;i<2;i++)if(server._socketClients[i])server._socketClients[i]->transportPool();for(;;){SOCKET s=accept(listener,nullptr,nullptr);if(s==INVALID_SOCKET)break;u_long one=1;ioctlsocket(s,FIONBIO,&one);int k=-1;for(int i=0;i<2;i++)if(!server._socketClients[i]||server._socketClients[i]->sock==INVALID_SOCKET){k=i;break;}if(k<0){closesocket(s);continue;}if(server._socketClients[k]){delete server._socketClients[k];server._socketClients[k]=nullptr;}auto*c=new FLProgNetworkTcpServerClient();c->sock=s;c->accepted=++gen;server._socketClients[k]=c;server._contexts[k].used=false;}server.pump();Sleep(1);}for(int i=0;i<2;i++)if(server._socketClients[i]){server._socketClients[i]->stop();server._socketClients[i]->transportPool();delete server._socketClients[i];}closesocket(listener);PROCESS_MEMORY_COUNTERS pmc{};pmc.cb=sizeof(pmc);GetProcessMemoryInfo(GetCurrentProcess(),&pmc,sizeof(pmc));std::printf("METRICS connect=%lu disconnect=%lu text=%lu binary=%lu requests=%lu peakWorkingSet=%llu peakPagefile=%llu\n",(unsigned long)server._connects,(unsigned long)server._disconnects,(unsigned long)server._texts,(unsigned long)server._binaries,(unsigned long)server._requestCount,(unsigned long long)pmc.PeakWorkingSetSize,(unsigned long long)pmc.PeakPagefileUsage);WSACleanup();return 0;}
`;

function request(port, pathName) {
  return new Promise((resolve, reject) => {
    const req = http.request({ host: '127.0.0.1', port, path: pathName, method: 'GET' }, (res) => {
      let body = ''; res.setEncoding('utf8'); res.on('data', (data) => body += data);
      res.on('end', () => resolve({ status: res.statusCode, body }));
    });
    const timer = setTimeout(() => req.destroy(new Error(`HTTP timeout ${pathName}`)), 4000);
    req.on('error', (error) => { clearTimeout(timer); reject(error); });
    req.on('close', () => clearTimeout(timer));
    req.end();
  });
}
function deniedWs(port) {
  return new Promise((resolve,reject)=>{
    const socket=net.connect(port,'127.0.0.1'); let data=''; const timer=setTimeout(()=>{socket.destroy();reject(new Error('second WS refusal timeout'));},4000);
    socket.on('connect',()=>socket.write(`GET /ws HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ${Buffer.from('independent-test').toString('base64')}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://127.0.0.1:${port}\r\n\r\n`));
    socket.on('data',d=>data+=d.toString()); socket.on('error',e=>{clearTimeout(timer);reject(new Error(`raw second WS socket error: ${e.message}; received=${JSON.stringify(data)}; server=${debugServerLog}`));}); socket.on('close',()=>{clearTimeout(timer);resolve({status:Number((data.match(/^HTTP\/1\.1 (\d+)/)||[])[1]||0),body:data});});
  });
}
function incompleteWsFrame(port) {
  return new Promise((resolve, reject) => {
    const socket = net.connect(port, '127.0.0.1');
    const key = crypto.randomBytes(16).toString('base64');
    let response = Buffer.alloc(0), frameStartedAt = 0, sentFrameStart = false;
    const timer = setTimeout(() => { socket.destroy(); reject(new Error('incomplete WS timeout test stalled')); }, 5000);
    socket.on('connect', () => {
      socket.write(`GET /ws HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ${key}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://127.0.0.1:${port}\r\n\r\n`);
    });
    socket.on('data', (chunk) => {
      response = Buffer.concat([response, chunk]);
      if (!sentFrameStart) {
        const split = response.indexOf(Buffer.from('\r\n\r\n'));
        if (split < 0) return;
        const headers = response.subarray(0, split).toString('ascii');
        const expected = crypto.createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
        if (!headers.startsWith('HTTP/1.1 101 ') || !headers.includes(`Sec-WebSocket-Accept: ${expected}`)) {
          clearTimeout(timer); socket.destroy(); reject(new Error(`bad raw WS handshake: ${headers}`)); return;
        }
        // A legal masked TEXT frame begins with FIN+TEXT (0x81). Deliberately
        // withhold the length, mask and payload to exercise the frame timeout.
        frameStartedAt = Date.now();
        sentFrameStart = true;
        socket.write(Buffer.from([0x81]));
      }
    });
    socket.on('error', (error) => {
      if (!sentFrameStart) { clearTimeout(timer); reject(error); }
    });
    socket.on('close', () => {
      clearTimeout(timer);
      if (!sentFrameStart) reject(new Error('stalled socket closed before partial frame'));
      else resolve({ elapsedMs: Date.now() - frameStartedAt, response });
    });
  });
}
function connectWs(port) {
  return new Promise((resolve, reject) => {
    const ws = new WebSocket(`ws://127.0.0.1:${port}/ws`);
    ws.binaryType = 'arraybuffer';
    const timer = setTimeout(() => { ws.close(); reject(new Error('WS open timeout')); }, 4000);
    ws.addEventListener('open', () => { clearTimeout(timer); resolve(ws); }, { once: true });
    ws.addEventListener('error', () => { clearTimeout(timer); reject(new Error('WS handshake failed')); }, { once: true });
  });
}
function echo(ws, text) {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error(`echo timeout ${text}`)), 4000);
    const cleanup = () => { clearTimeout(timer); ws.removeEventListener('message', onMessage); ws.removeEventListener('error', onError); };
    const onMessage = (event) => { cleanup(); resolve(String(event.data)); };
    const onError = () => { cleanup(); reject(new Error(`WS error waiting for echo ${text}`)); };
    ws.addEventListener('message', onMessage, { once: true });
    ws.addEventListener('error', onError, { once: true });
    ws.send(text);
  });
}
function echoBinary(ws, expected) {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('binary echo timeout')), 4000);
    const cleanup = () => { clearTimeout(timer); ws.removeEventListener('message', onMessage); ws.removeEventListener('error', onError); };
    const onMessage = (event) => {
      const actual = Buffer.from(event.data);
      cleanup();
      if (actual.equals(expected)) resolve();
      else reject(new Error(`binary echo mismatch: ${actual.toString('hex')} != ${expected.toString('hex')}`));
    };
    const onError = () => { cleanup(); reject(new Error('WS error waiting for binary echo')); };
    ws.addEventListener('message', onMessage, { once: true });
    ws.addEventListener('error', onError, { once: true });
    ws.send(new Uint8Array(expected));
  });
}
function closed(ws) {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('WS close timeout')), 4000);
    ws.addEventListener('close', () => { clearTimeout(timer); resolve(); }, { once: true });
  });
}
async function runStress(port) {
  const durationMs = Number(process.env.FLPROG_HTTP_LOOPBACK_STRESS_MS || 180000);
  const started = Date.now(), deadline = started + durationMs;
  let cycles = 0, textCount = 0, binaryCount = 0, httpCount = 0;
  const memoryStart = process.memoryUsage();
  let nodePeakRss = memoryStart.rss;
  while (Date.now() < deadline) {
    nodePeakRss = Math.max(nodePeakRss, process.memoryUsage().rss);
    const cycle = cycles++;
    const ws = await connectWs(port);
    for (let messageIndex = 0; messageIndex < 6; messageIndex++) {
      const message = `stress-text-${cycle}-${messageIndex}-0123456789`;
      const received = await echo(ws, message);
      if (received !== message) throw new Error(`text ${cycle}/${messageIndex} mismatch: ${received}`);
      textCount++;
    }
    if (cycle % 2 === 0) {
      const bytes = Buffer.from([0, cycle, 0xFF, 0x80, 0x00, 0x41, 0x7F, 0xFE, cycle ^ 0xA5]);
      await echoBinary(ws, bytes);
      binaryCount++;
    }
    const setting = `value-${cycle}`;
    for (const [requestPath, expectedBody] of [
      [`/settings/save/${setting}`, 'saved'],
      ['/page/a', `/page/a=${setting}`],
      ['/page/b', `/page/b=${setting}`],
    ]) {
      const response = await request(port, requestPath);
      if (response.status !== 200 || response.body !== expectedBody)
        throw new Error(`HTTP ${requestPath} while WS active in cycle ${cycle}: ${JSON.stringify(response)}`);
      httpCount++;
    }
    if (cycle % 2 === 0) {
      const response = await request(port, '/');
      if (response.status !== 200 || response.body !== 'http-ok')
        throw new Error(`HTTP while WS open in cycle ${cycle}: ${JSON.stringify(response)}`);
      httpCount++;
    }
    const closeWait = closed(ws);
    ws.close(1000, `cycle-${cycle}`);
    await closeWait;
  }
  const after = await request(port, '/');
  if (after.status !== 200 || after.body !== 'http-ok') throw new Error('HTTP after stress closes failed');
  httpCount++;
  const metrics = await request(port, '/metrics');
  const expectedRequests = cycles * 4 + Math.ceil(cycles / 2) + 2;
  const expected = `connect=${cycles} disconnect=${cycles} text=${textCount} binary=${binaryCount} requests=${expectedRequests}`;
  if (metrics.status !== 200 || !metrics.body.includes(expected))
    throw new Error(`final counters mismatch: expected ${expected}, got ${metrics.body}`);
  const elapsedMs = Date.now() - started;
  if (elapsedMs < durationMs || (durationMs >= 180000 && cycles < 3))
    throw new Error(`stress integrity failure: elapsedMs=${elapsedMs} cycles=${cycles}`);
  const memoryEnd = process.memoryUsage();
  const seconds = elapsedMs / 1000;
  console.log(`stress passed: elapsedMs=${elapsedMs} cycles=${cycles} text=${textCount} binary=${binaryCount} http=${httpCount} errors=0`);
  console.log(`throughput cyclesPerSecond=${(cycles / seconds).toFixed(3)} textPerSecond=${(textCount / seconds).toFixed(3)} binaryPerSecond=${(binaryCount / seconds).toFixed(3)} clientHttpPerSecond=${(httpCount / seconds).toFixed(3)}`);
  console.log(`nodeMemory startRss=${memoryStart.rss} endRss=${memoryEnd.rss} sampledPeakRss=${nodePeakRss} startHeap=${memoryStart.heapUsed} endHeap=${memoryEnd.heapUsed}`);
  console.log(metrics.body);
}
async function runTimeoutRecovery(port) {
  const stalled = await incompleteWsFrame(port);
  if (stalled.elapsedMs < 200 || stalled.elapsedMs > 2500)
    throw new Error(`incomplete-frame timeout outside expected range: ${stalled.elapsedMs} ms`);
  const recovered = await connectWs(port);
  if (await echo(recovered, 'after-timeout') !== 'after-timeout')
    throw new Error('WebSocket echo failed after timed-out slot was released');
  await new Promise((resolve) => setTimeout(resolve, 450));
  if (await echo(recovered, 'after-idle') !== 'after-idle')
    throw new Error('normal idle WebSocket closed after the frame timeout interval');
  const concurrentHttp = await request(port, '/');
  if (concurrentHttp.status !== 200 || concurrentHttp.body !== 'http-ok')
    throw new Error(`HTTP while recovered WS active: ${JSON.stringify(concurrentHttp)}`);
  const closeWait = closed(recovered); recovered.close(1000, 'done'); await closeWait;
  const after = await request(port, '/');
  if (after.status !== 200 || after.body !== 'http-ok') throw new Error('HTTP after timeout recovery failed');
  const metrics = await request(port, '/metrics');
  const expected = 'connect=2 disconnect=2 text=2 binary=0';
  if (metrics.status !== 200 || !metrics.body.includes(expected))
    throw new Error(`timeout callback counters mismatch: expected ${expected}, got ${metrics.body}`);
  console.log(`timeout recovery passed: partialFrame=0x81 timeoutMs=300 observed=${stalled.elapsedMs}`);
  console.log(metrics.body);
}
async function main() {
  const stressMode = process.argv.includes('--stress');
  const timeoutMode = process.argv.includes('--timeout');
  if (typeof WebSocket !== 'function') throw new Error('Node built-in WebSocket missing');
  if (!fs.existsSync(clExe) || !fs.existsSync(vsDevCmd)) throw new Error('MSVC BuildTools missing');
  const cppFile = path.join(hostDir, 'loopback_server.cpp');
  const exeFile = path.join(hostDir, 'loopback_server.exe');
  const batchFile = path.join(hostDir, 'build.cmd');
  fs.mkdirSync(hostDir, { recursive: true });
  fs.writeFileSync(cppFile, harness, 'utf8');
  fs.writeFileSync(batchFile, [
    '@echo off', `cd /d "${hostDir}"`, `call "${vsDevCmd}" >nul`, 'if errorlevel 1 exit /b 1',
    `"${clExe}" /nologo /EHsc /std:c++17 /utf-8 "${cppFile}" /Fo:"${path.join(hostDir, 'loopback_server.obj')}" /Fe:"${exeFile}"`,
    'exit /b %errorlevel%', ''
  ].join('\r\n'), 'utf8');
  const build = spawnSync('cmd.exe', ['/d', '/c', batchFile], {
    cwd: hostDir, encoding: 'utf8', windowsHide: true, timeout: 30000
  });
  if (build.status !== 0) throw new Error(`MSVC compile failed:\n${build.stdout}\n${build.stderr}`);
  console.log('MSVC compile: PASS');
  const serverMode = stressMode ? ['--stress'] : (timeoutMode ? ['--timeout'] : []);
  const proc = spawn(exeFile, serverMode, {
    cwd: hostDir, windowsHide: true, stdio: ['pipe', 'pipe', 'pipe']
  });
  let stderrTail = '';
  proc.stderr.on('data', (data) => {
    stderrTail = (stderrTail + data.toString()).slice(-4000);
    debugServerLog = stderrTail;
  });
  let stdoutBuffer = '';
  const port = await new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('server start timeout')), 4000);
    proc.stdout.on('data', (data) => {
      stdoutBuffer += data.toString();
      const match = stdoutBuffer.match(/PORT (\d+)/);
      if (match) { clearTimeout(timer); resolve(Number(match[1])); }
    });
    proc.on('exit', (code) => reject(new Error(`server exit ${code}: ${stdoutBuffer} ${stderrTail}`)));
  });
  try {
    if (stressMode) {
      await runStress(port);
      return;
    }
    if (timeoutMode) {
      await runTimeoutRecovery(port);
      return;
    }
    const passed = [];
    let response = await request(port, '/');
    if (response.status !== 200 || response.body !== 'http-ok') throw new Error(`initial HTTP ${JSON.stringify(response)}`);
    passed.push('initial HTTP');
    const ws = await connectWs(port);
    if (await echo(ws, 'first') !== 'first' || await echo(ws, 'again') !== 'again') throw new Error('text echo mismatch');
    passed.push('first and repeated WS echo');
    for (let i = 1; i <= 5; i++) {
      response = await request(port, '/');
      if (response.status !== 200 || response.body !== 'http-ok') throw new Error(`HTTP ${i} while WS active ${JSON.stringify(response)}`);
    }
    passed.push('five back-to-back HTTP requests while WS active');
    response = await deniedWs(port);
    if (response.status !== 503) throw new Error(`second WS expected 503, got ${response.status}: ${response.body}`);
    passed.push('second WS refused with 503');
    let closeWait = closed(ws); ws.close(1000, 'test complete'); await closeWait;
    passed.push('graceful close');
    const ws2 = await connectWs(port);
    if (await echo(ws2, 'reconnect') !== 'reconnect') throw new Error('reconnect echo mismatch');
    closeWait = closed(ws2); ws2.close(1000, 'done'); await closeWait;
    passed.push('reconnect and echo');
    response = await request(port, '/');
    if (response.status !== 200 || response.body !== 'http-ok') throw new Error(`HTTP after disconnect ${JSON.stringify(response)}`);
    response = await request(port, '/metrics');
    if (!/connect=2 disconnect=2 text=3 binary=0/.test(response.body)) throw new Error(`wrong events ${response.body}`);
    passed.push('HTTP after disconnect; exact CONNECT/DISCONNECT counts');
    console.log('PASS loopback HTTP/WS: ' + passed.join(' | '));
  } finally {
    if (proc.exitCode === null) {
      proc.stdin.write('x');
      const exited = await Promise.race([once(proc, 'exit').then(() => true), new Promise((resolve) => setTimeout(() => resolve(false), 1500))]);
      if (!exited) proc.kill();
    }
    if (stressMode && stdoutBuffer.includes('METRICS')) console.log(stdoutBuffer.trim());
  }
}
main().catch((error) => { console.error(error.stack || error); process.exitCode = 1; });
