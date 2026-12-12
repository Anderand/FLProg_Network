'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const testDir = __dirname;
const library = path.resolve(testDir, '..');
const source = fs.readFileSync(path.join(library, 'src/service/flprogNetworkHttpServer.cpp'), 'utf8').replace(/\r/g, '');
const tcpSource = fs.readFileSync(path.join(library, 'src/protocol/flprogNetworkTcpServer.cpp'), 'utf8').replace(/\r/g, '');
const vcvars = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat';
const cl = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';

function methodFrom(text, signature) {
  const start = text.indexOf(signature);
  assert.notEqual(start, -1, `missing production method: ${signature}`);
  const open = text.indexOf('{', start);
  let depth = 0;
  for (let i = open; i < text.length; i++) {
    if (text[i] === '{') depth++;
    else if (text[i] === '}' && --depth === 0) return text.slice(start, i + 1);
  }
  assert.fail(`unclosed production method: ${signature}`);
}
const httpMethod = signature => methodFrom(source, signature);
const tcpMethod = signature => methodFrom(tcpSource, signature);

const prelude = String.raw`
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <new>
#define FLPROG_HTTP_SERVER_MAX_SHARED_LISTENERS 3
#define FLPROG_HTTP_SERVER_MAX_CLIENTS 4
#define FLPROG_HTTP_SERVER_MAX_REQUEST_LINE 255
#define FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET 1
#define FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES 64
#define FLPROG_HTTP_SERVER_MAX_BODY_BYTES 128
#define FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES 256
#define FLPROG_HTTP_SERVER_STATE_REQUEST_LINE 1
#define FLPROG_HTTP_SERVER_STATE_IDLE 0
#define FLPROG_HTTP_SERVER_EVENT_CLIENT_CLOSED 4
#define FLPROG_NETWORK_PROFILE_WIFI_ONLY 0
#define FLPROG_NETWORK_HAS_STM32_ETHERNET 0
#define FLPROG_WEB_SERVER_UNKNOWN 255
#define FLPROG_NETWORK_MODE_WIFI 1
#define FLPROG_NETWORK_MODE_ETHERNET 2
#define FLPROG_NETWORK_ROUTE_DEFAULT 0
#define FLPROG_NETWORK_ROUTE_WIFI 1
#define FLPROG_NETWORK_ROUTE_WIFI_AP 2
#define FLPROG_NETWORK_ROUTE_ETHERNET 3
#define FLPROG_TRANSPORT_NONE 0
#define FLPROG_TRANSPORT_WIFI 1
#define FLPROG_TRANSPORT_WIFI_AP 2
#define FLPROG_TRANSPORT_WIZNET 3
static uint32_t fakeMillis = 100;
static uint32_t millis() { return fakeMillis; }

class FLProgNetworkInterface {
public:
  uint8_t mode = FLPROG_NETWORK_MODE_WIFI;
  bool wifiReady = false, apReady = false, ethReady = false, apMode = false;
  uint8_t networkMode() const { return mode; }
  bool wifiIsReady() const { return wifiReady; }
  bool accessPointIsReady() const { return apReady; }
  bool isReady() const { return ethReady; }
  bool accessPointMode() const { return apMode; }
  bool readyFor(uint8_t route) const {
    if (route == FLPROG_NETWORK_ROUTE_WIFI) return wifiReady;
    if (route == FLPROG_NETWORK_ROUTE_WIFI_AP) return apReady;
    if (route == FLPROG_NETWORK_ROUTE_ETHERNET) return ethReady;
    return wifiReady || apReady || ethReady;
  }
};

struct FakePosixBackend { uint32_t closes=0; void close() { ++closes; } };
struct FakeWiznetBackend { uint32_t changes=0; void setServerMode(bool) { ++changes; } };
class FLProgNetworkSocket {
public:
  bool attached=false; uint32_t ends=0;
  bool isAttached() const { return attached; }
  void end() { ++ends; attached=false; }
};
class FLProgNetworkTcpServerClient : public FLProgNetworkSocket {
public:
  uint8_t _slotId=0xFF, _transportId=0;
  bool _used=false, _listener=false, _accepted=false, _pendingAccept=false, _cleanupRequested=false;
  uint8_t _acceptGeneration=0;
  uint32_t _acceptedAt=0, _lastActivityAt=0, _rxBytes=0, _txBytes=0, received=0, sent=0;
  bool connectReady=false;
  FakePosixBackend _posixBackend;
  FakeWiznetBackend _wiznetBackend;
  uint8_t route = 0;
  bool active() const { return _used && _accepted; }
  bool connected() const { return connectReady; }
  bool promoteAccepted();
  void releaseSlot();
  uint32_t acceptedAt() const { return _acceptedAt; }
  uint8_t acceptGeneration() const { return _acceptGeneration; }
  uint32_t rxBytes() const { return _rxBytes; }
  uint32_t txBytes() const { return _txBytes; }
};
struct TcpSlotTailWithoutGeneration {
  uint8_t slot, transport;
  bool used, listener, accepted, pendingAccept, cleanupRequested;
  uint32_t acceptedAt;
};
struct TcpSlotTailWithGeneration {
  uint8_t slot, transport;
  bool used, listener, accepted, pendingAccept, cleanupRequested;
  uint8_t acceptGeneration;
  uint32_t acceptedAt;
};
static_assert(sizeof(TcpSlotTailWithoutGeneration)==sizeof(TcpSlotTailWithGeneration),
              "accept generation must occupy the existing TCP flag padding");

class FLProgNetworkTcpServer {
public:
  FLProgNetworkInterface *network = nullptr;
  uint16_t port = 0;
  uint8_t route = 0, capacity = 0;
  uint32_t poolCalls = 0;
  FLProgNetworkTcpServerClient clients[4];
  bool begin(FLProgNetworkInterface &n, uint16_t p, uint8_t r, uint8_t c) {
    network=&n; port=p; route=r; capacity=c; return true;
  }
  bool beginChild(FLProgNetworkInterface &n, uint16_t p, uint8_t r, uint8_t c) {
    return begin(n,p,r,c);
  }
  void end() { for (auto &c:clients) { c._used=false; c._accepted=false; } }
  void pool() {
    ++poolCalls;
    if (network && !network->readyFor(route))
      for (auto &c:clients) { c._used=false; c._accepted=false; } // model transport loss, not socket parsing
  }
  FLProgNetworkTcpServerClient *client(uint8_t i) { return i<capacity ? &clients[i] : nullptr; }
  uint8_t boundTransportId() const {
    if (!network || !network->readyFor(route)) return FLPROG_TRANSPORT_NONE;
    return route==FLPROG_NETWORK_ROUTE_ETHERNET ? FLPROG_TRANSPORT_WIZNET :
      (route==FLPROG_NETWORK_ROUTE_WIFI_AP ? FLPROG_TRANSPORT_WIFI_AP : FLPROG_TRANSPORT_WIFI);
  }
  void setRoute(uint8_t value) { route=value; }
};

struct ClientContext {
  struct WebSocketScratch { uint8_t bytes[96]; };
  bool used=false;
  uint8_t state=0, error=0;
  uint32_t startedAt=0, lastActivityAt=0, observedAcceptedAt=0;
  FLProgNetworkTcpServer *ownerServer=nullptr;
  uint8_t ownerSlot=0, method=0;
  uint8_t websocketUpgradePending=0, observedAcceptGeneration=0;
  union { char line[FLPROG_HTTP_SERVER_MAX_REQUEST_LINE+1]; WebSocketScratch websocket; };
  uint16_t lineLength=0;
  uint32_t marker=0;
  ClientContext() : line{} {}
};

class FLProgNetworkHttpServer {
public:
  FLProgNetworkTcpServer _tcpServer;
  FLProgNetworkTcpServer *_legacySecondaryTcpServer=nullptr;
  FLProgNetworkTcpServer *_sharedListeners[FLPROG_HTTP_SERVER_MAX_SHARED_LISTENERS]{};
  uint8_t _sharedListenerCount=0;
  FLProgNetworkHttpServer *_legacyGroupMaster=nullptr;
  uint8_t _legacyGroupAttached=0;
  uint16_t _legacyGroupEpoch=0;
  FLProgNetworkInterface *_legacyNetwork=nullptr;
  FLProgNetworkInterface *_serviceNetwork=nullptr;
  bool _legacyAutoStart=false, _running=false, _ending=false, _deferredEndPending=false;
  bool _browserHeaderCompatibility=false;
  uint8_t _webSocketCallbackDepth=0, _route=0, _maxClients=2, _legacySecondaryRoute=0;
  uint16_t _port=80, _skippingEvents=0, _skipCounter=0;
  uint8_t _clientCapacity=2;
  uint16_t _events=0;
  ClientContext _storage[FLPROG_HTTP_SERVER_MAX_CLIENTS];
  ClientContext *_clients=_storage;
  static constexpr uint16_t _requestTimeoutMs=1000;
  static constexpr size_t _MaxListeners=FLPROG_HTTP_SERVER_MAX_SHARED_LISTENERS;
  static constexpr size_t _MaxClients=FLPROG_HTTP_SERVER_MAX_CLIENTS;
  uint32_t servedWifi=0, servedEthernet=0, disconnectEvents=0;
  uint32_t servedContexts[FLPROG_HTTP_SERVER_MAX_CLIENTS]{};
  static FLProgNetworkHttpServer *_legacyGroupMasters[4];

  bool begin(FLProgNetworkInterface &network, uint16_t p, uint8_t route, uint8_t maxClients) {
    _running=true; _port=p; _route=route; _maxClients=maxClients==1?2:maxClients;
    _clientCapacity=_maxClients; _serviceNetwork=&network;
    for (uint8_t i=0;i<_clientCapacity;i++) resetContext(_clients[i],false);
    return _tcpServer.begin(network,p,route,_maxClients);
  }
  FLProgNetworkInterface *serviceNetwork() { return _serviceNetwork; }
  void end() { _running=false; _sharedListenerCount=0; _serviceNetwork=nullptr; }
  void notifyWebSocketDisconnect(uint8_t, ClientContext &) { ++disconnectEvents; }
  void updateClient(uint8_t i, FLProgNetworkTcpServerClient &client) {
    ++servedContexts[i];
    if (client.route==FLPROG_NETWORK_ROUTE_ETHERNET) ++servedEthernet; else ++servedWifi;
  }
  void resetContext(ClientContext &ctx, bool usedValue);
  bool addSharedListener(FLProgNetworkInterface &, uint8_t);
  void poolLegacyGroupFollower();
  void pool();
};
FLProgNetworkHttpServer *FLProgNetworkHttpServer::_legacyGroupMasters[4]={nullptr,nullptr,nullptr,nullptr};
`;

const test = String.raw`
static void addRequest(FLProgNetworkTcpServer &tcp, uint8_t slot, uint32_t acceptedAt, uint8_t route, uint8_t generation=1) {
  auto &client=tcp.clients[slot]; client._used=true; client._accepted=true;
  client._acceptedAt=acceptedAt; client._acceptGeneration=generation; client.route=route;
  client.received++; // represents a pending request byte; HTTP parser is intentionally not part of this probe
}
static void pumpPrimaryAndHttp(FLProgNetworkHttpServer &server) {
  server._tcpServer.pool(); // network.pool() runs the managed TCP server before HTTP service
  server.pool();
}
int main() {
  FLProgNetworkTcpServerClient accepted;
  assert(!accepted.promoteAccepted());
  assert(accepted.acceptGeneration()==0 && accepted.acceptedAt()==0);
  accepted._used=true; accepted._pendingAccept=true; accepted.connectReady=false;
  assert(!accepted.promoteAccepted());
  assert(accepted.acceptGeneration()==0 && accepted._pendingAccept);
  accepted.connectReady=true; fakeMillis=777;
  assert(accepted.promoteAccepted());
  assert(accepted.acceptGeneration()==1 && accepted.acceptedAt()==777);
  assert(!accepted.promoteAccepted()); // already accepted does not create a generation
  accepted.releaseSlot();
  assert(accepted.acceptGeneration()==1 && accepted.acceptedAt()==0);
  accepted._used=true; accepted._pendingAccept=true; accepted.connectReady=true;
  assert(accepted.promoteAccepted());
  assert(accepted.acceptGeneration()==2 && accepted.acceptedAt()==777);

  FLProgNetworkInterface wifi, w5500;
  wifi.mode=FLPROG_NETWORK_MODE_WIFI; wifi.wifiReady=false;
  w5500.mode=FLPROG_NETWORK_MODE_ETHERNET; w5500.ethReady=true;
  FLProgNetworkHttpServer master, follower;
  master._legacyNetwork=&wifi; master._legacyAutoStart=true; master._port=80;
  follower._legacyNetwork=&w5500; follower._legacyAutoStart=true; follower._port=80;
  follower._legacyGroupMaster=&master;

  // First interface unavailable: the ready W5500 follower starts the master.
  follower.poolLegacyGroupFollower();
  assert(master._running && master._route==FLPROG_NETWORK_ROUTE_ETHERNET);
  assert(master.serviceNetwork()==&w5500 && master._sharedListenerCount==0);
  addRequest(master._tcpServer,0,10,FLPROG_NETWORK_ROUTE_ETHERNET);
  pumpPrimaryAndHttp(master);
  assert(master.servedEthernet==1 && master._clients[0].ownerServer==&master._tcpServer);

  // Later Wi-Fi comes up and is attached to the same handler/context owner.
  wifi.wifiReady=true;
  follower.poolLegacyGroupFollower();
  assert(master._sharedListenerCount==1);
  auto *wifiListener=master._sharedListeners[0];
  assert(wifiListener && wifiListener->port==80 && wifiListener->route==FLPROG_NETWORK_ROUTE_WIFI);
  addRequest(*wifiListener,0,20,FLPROG_NETWORK_ROUTE_WIFI);
  pumpPrimaryAndHttp(master);
  assert(master.servedEthernet==2 && master.servedWifi==1);
  assert(master._clients[0].ownerServer==&master._tcpServer);
  assert(master._clients[1].ownerServer==wifiListener && master._clients[1].ownerSlot==0);

  // Loss of the primary Ethernet route reaps only that client; Wi-Fi remains served.
  w5500.ethReady=false;
  pumpPrimaryAndHttp(master);
  assert(!master._tcpServer.clients[0].active());
  assert(master._clients[0].ownerServer==nullptr);
  assert(master._clients[1].ownerServer==wifiListener && master.servedWifi>=2);
  w5500.ethReady=true;
  addRequest(master._tcpServer,0,30,FLPROG_NETWORK_ROUTE_ETHERNET);
  pumpPrimaryAndHttp(master);
  assert(master._clients[0].ownerServer==&master._tcpServer && master.servedEthernet>=3);

  // Shared Wi-Fi listener also survives loss/recovery and reuses a free context.
  wifi.wifiReady=false; pumpPrimaryAndHttp(master);
  assert(!wifiListener->clients[0].active() && master._clients[1].ownerServer==nullptr);
  wifi.wifiReady=true; addRequest(*wifiListener,0,40,FLPROG_NETWORK_ROUTE_WIFI);
  pumpPrimaryAndHttp(master);
  assert(master._clients[1].ownerServer==wifiListener && master.servedWifi>=3);

  // Probe same listener+slot+millisecond reuse across an intentionally skipped HTTP pass.
  wifiListener->clients[0]._used=false; wifiListener->clients[0]._accepted=false;
  pumpPrimaryAndHttp(master); // release the second parser context
  auto &oldClient=master._tcpServer.clients[1];
  oldClient._used=true; oldClient._accepted=true; oldClient.route=FLPROG_NETWORK_ROUTE_ETHERNET;
  oldClient._acceptedAt=777; oldClient._acceptGeneration=5;
  master._skippingEvents=0;
  pumpPrimaryAndHttp(master); // establish the previous generation's ownership
  ClientContext *oldContext=nullptr;
  for(uint8_t i=0;i<master._clientCapacity;i++)
    if(master._clients[i].ownerServer==&master._tcpServer && master._clients[i].ownerSlot==1) oldContext=&master._clients[i];
  assert(oldContext!=nullptr); oldContext->marker=0xC0FFEE;
  master._skippingEvents=1; master._skipCounter=0;
  oldClient._used=false; oldClient._accepted=false; // TCP reap releases this remote slot
  addRequest(master._tcpServer,1,777,FLPROG_NETWORK_ROUTE_ETHERNET,6); // same millis, newer TCP slot generation
  pumpPrimaryAndHttp(master); // skip counter consumes the lost generation transition
  pumpPrimaryAndHttp(master); // accepted tuple now matches the previous generation
  assert(oldContext->marker==0 && oldContext->observedAcceptGeneration==6);
  assert(master.servedEthernet>=5);

  // Reverse readiness order: Wi-Fi starts the master, then W5500 becomes a child listener.
  FLProgNetworkInterface wifiFirst, ethernetLater;
  wifiFirst.mode=FLPROG_NETWORK_MODE_WIFI; wifiFirst.wifiReady=true;
  ethernetLater.mode=FLPROG_NETWORK_MODE_ETHERNET; ethernetLater.ethReady=true;
  FLProgNetworkHttpServer wifiMaster, ethernetFollower;
  wifiMaster._legacyNetwork=&wifiFirst; wifiMaster._legacyAutoStart=true; wifiMaster._port=80;
  ethernetFollower._legacyNetwork=&ethernetLater; ethernetFollower._legacyAutoStart=true;
  ethernetFollower._port=80; ethernetFollower._legacyGroupMaster=&wifiMaster;
  wifiMaster.pool();
  assert(wifiMaster._running && wifiMaster._route==FLPROG_NETWORK_ROUTE_WIFI);
  ethernetFollower.poolLegacyGroupFollower();
  assert(wifiMaster._sharedListenerCount==1 &&
         wifiMaster._sharedListeners[0]->route==FLPROG_NETWORK_ROUTE_ETHERNET);
  addRequest(wifiMaster._tcpServer,0,50,FLPROG_NETWORK_ROUTE_WIFI);
  addRequest(*wifiMaster._sharedListeners[0],0,60,FLPROG_NETWORK_ROUTE_ETHERNET);
  wifiMaster.pool();
  assert(wifiMaster.servedWifi==1 && wifiMaster.servedEthernet==1);
  std::cout << "PASS dev28: production TCP accept generation success/failure/release, dual listener pool/reconnect, same-time slot reuse resets HTTP context\n";
  return 0;
}
`;

const methods = [
  httpMethod('bool FLProgNetworkHttpServer::addSharedListener('),
  httpMethod('void FLProgNetworkHttpServer::resetContext('),
  httpMethod('void FLProgNetworkHttpServer::poolLegacyGroupFollower()'),
  httpMethod('void FLProgNetworkHttpServer::pool()'),
  tcpMethod('bool FLProgNetworkTcpServerClient::promoteAccepted()'),
  tcpMethod('void FLProgNetworkTcpServerClient::releaseSlot()')
].join('\n\n');
for (const signature of [
  'bool FLProgNetworkTcpServerClient::adoptPosix(',
  'bool FLProgNetworkTcpServerClient::adoptWifiClient(',
  'bool FLProgNetworkTcpServerClient::adoptStm32('
]) {
  const body = tcpMethod(signature);
  assert.doesNotMatch(body, /_acceptGeneration\s*=/, `${signature} must preserve the slot generation`);
}
const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'flprog-dual28-host-'));
try {
  const cppPath = path.join(temp, 'Dual28SharedPoolHost.cpp');
  const exePath = path.join(temp, 'Dual28SharedPoolHost.exe');
  const batchPath = path.join(temp, 'build.cmd');
  fs.writeFileSync(cppPath, prelude + '\n' + methods + '\n' + test, 'utf8');
  fs.writeFileSync(batchPath, [
    '@echo off', `cd /d "${temp}"`, `call "${vcvars}" >nul`, 'if errorlevel 1 exit /b 1',
    `"${cl}" /nologo /EHsc /std:c++17 /utf-8 "${cppPath}" /Fo:"${path.join(temp,'Dual28SharedPoolHost.obj')}" /Fe:"${exePath}"`,
    'if errorlevel 1 exit /b 1', `"${exePath}"`, 'exit /b %errorlevel%', ''
  ].join('\r\n'), 'utf8');
  const result = spawnSync('cmd.exe', ['/d', '/c', batchPath], { encoding:'utf8', windowsHide:true, timeout:30000 });
  assert.equal(result.status, 0, `${result.stdout || ''}\n${result.stderr || ''}`);
  assert.match(result.stdout, /PASS dev28/);
  console.log(result.stdout.trim());
} finally {
  if (process.env.FLPROG_DUAL28_KEEP_TEMP !== '1')
    fs.rmSync(temp, { recursive:true, force:true, maxRetries:5, retryDelay:100 });
}
