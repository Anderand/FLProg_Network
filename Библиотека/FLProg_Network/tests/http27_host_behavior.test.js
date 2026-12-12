'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const root = path.join(__dirname, '..');
const cpp = fs.readFileSync(path.join(root, 'src/service/flprogNetworkHttpServer.cpp'), 'utf8').replace(/\r/g, '');
const vsDevCmd = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat';
const clExe = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';

function extractMethod(signature) {
  const start = cpp.indexOf(signature);
  assert.notEqual(start, -1, `missing source method: ${signature}`);
  const open = cpp.indexOf('{', start);
  let depth = 0;
  for (let i = open; i < cpp.length; i++) {
    if (cpp[i] === '{') depth++;
    else if (cpp[i] === '}' && --depth === 0) return cpp.slice(start, i + 1);
  }
  assert.fail(`unclosed source method: ${signature}`);
}

test('production HTTP route registration and disconnect logic pass host behavior checks', {
  skip: !fs.existsSync(clExe) || !fs.existsSync(vsDevCmd)
}, () => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'http27-host-'));
  try {
    const cppPath = path.join(temp, 'http27_host.cpp');
    const exePath = path.join(temp, 'http27_host.exe');
    const batchPath = path.join(temp, 'run.cmd');
    const route = extractMethod('bool FLProgNetworkHttpServer::addHandler(\n    const char *uriValue,\n    FLProgNetworkHttpServerCallback callback,\n    uint8_t methodValue)');
    const methodName = extractMethod('bool FLProgNetworkHttpServer::addHandler(\n    const char *uriValue,\n    FLProgNetworkHttpServerCallback callback,\n    const char *methodValue)');
    const equals = extractMethod('bool FLProgNetworkHttpServer::equalsIgnoreCase(');
    const copy = extractMethod('void FLProgNetworkHttpServer::copyBounded(');
    const disconnect = extractMethod('void FLProgNetworkHttpServer::notifyWebSocketDisconnect(');
    const flush = extractMethod('void FLProgNetworkHttpServer::flushResponse(');
    const consume = extractMethod('bool FLProgNetworkHttpServer::consumeWebSocketByte(');
    const finish = extractMethod('bool FLProgNetworkHttpServer::finishWebSocketFrame(');
    const parseHeaders = extractMethod('bool FLProgNetworkHttpServer::parseHeaderLine(');
    const accept = extractMethod('bool FLProgNetworkHttpServer::acceptWebSocketUpgrade(');
    const hasWsHeader = extractMethod('bool FLProgNetworkHttpServer::hasWebSocketHeader(');
    const wsToken = extractMethod('bool wsTokenEquals(');
    const wsHasToken = extractMethod('bool wsHasToken(');
    const wsB64Value = extractMethod('int wsBase64Value(');
    const wsValidKey = extractMethod('bool wsValidKey(');
    const wsSha = extractMethod('void wsSha1(');
    const wsB64Encode = extractMethod('void wsBase64Encode20(');
    const prelude = String.raw`
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <new>
#include <iostream>
#include <string>
#define FLPROG_HTTP_SERVER_MAX_URI_LENGTH 191U
#define FLPROG_HTTP_SERVER_MAX_HANDLERS 32
#define FLPROG_HTTP_SERVER_MAX_HEADERS 8
#define FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET 1
#define FLPROG_HTTP_SERVER_MAX_HEADER_KEY_LENGTH 31
#define FLPROG_HTTP_SERVER_MAX_HEADER_VALUE_LENGTH 127
#define FLPROG_HTTP_SERVER_MAX_HOST_LENGTH 95
#define FLPROG_HTTP_SERVER_ERROR_BAD_HEADER 5U
#define FLPROG_HTTP_SERVER_ERROR_TOO_MANY_HEADERS 6U
#define FLPROG_HTTP_SERVER_ERROR_BAD_LENGTH 7U
#define FLPROG_HTTP_SERVER_ERROR_UNSUPPORTED_TRANSFER 8U
#define FLPROG_HTTP_SERVER_ERROR_SERVICE_LIMIT 2U
#define FLPROG_HTTP_SERVER_ERROR_RESPONSE_TOO_LARGE 9U
#define FLPROG_HTTP_SERVER_EVENT_REQUEST 2U
#define FLPROG_HTTP_SERVER_MAX_REQUEST_LINE 255U
#define FLPROG_HTTP_SERVER_MAX_BODY_BYTES 1024U
#define FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES 256U
#define FLPROG_WEB_SERVER_GET 1U
#define FLPROG_HTTP_SERVER_REGISTER_OK 0U
#define FLPROG_HTTP_SERVER_REGISTER_INVALID 1U
#define FLPROG_HTTP_SERVER_REGISTER_CAPACITY 2U
#define FLPROG_HTTP_SERVER_REGISTER_MEMORY 3U
#define FLPROG_HTTP_SERVER_REGISTER_WEBSOCKET_UNAVAILABLE 4U
#define FLPROG_WEB_SERVER_UNKNOWN 255U
#define FLPROG_HTTP_SERVER_STATE_WEBSOCKET 5U
#define FLPROG_HTTP_SERVER_STATE_SENDING 4U
#define FLPROG_HTTP_SERVER_STATE_CLOSING 6U
#define FLPROG_HTTP_SERVER_STATE_REQUEST_LINE 1U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT 4U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT 1U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT 2U
#define FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_BINARY 3U
#define FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES 256U
#define FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES 2048U
#define FLPROG_HTTP_SERVER_EVENT_RESPONSE 1U
#define FLPROG_TRANSPORT_WIFI 1U
#define FLPROG_TRANSPORT_WIFI_AP 4U
#define WS_STATE_CLOSING 3U
#define WS_STATE_CONNECTED 2U
struct FLProgNetworkHttpServer;
using FLProgNetworkHttpServerCallback = void (*)(FLProgNetworkHttpServer *);
struct FLProgNetworkTcpServerClient {
  bool closed = false; size_t maxWrite = 4; std::string output;
  uint8_t transportId() const { return FLPROG_TRANSPORT_WIFI; }
  size_t write(const uint8_t *data, size_t length) { size_t n = length < maxWrite ? length : maxWrite; output.append(reinterpret_cast<const char *>(data), n); return n; }
  void stop() { closed = true; }
};
struct FLProgNetworkHttpServerPair { char key[32]; char value[128]; };
class FLProgNetworkHttpServer {
public:
  struct Handler { char uri[FLPROG_HTTP_SERVER_MAX_URI_LENGTH + 1]; uint8_t method; FLProgNetworkHttpServerCallback callback; };
  struct WebSocketScratch {
    uint8_t phase, headerStep, frameOpcode, messageOpcode, fin, fragmented;
    uint8_t extLengthBytes, extLengthRead, maskRead, mask[4];
    uint32_t frameLength, frameRead;
    uint16_t messageLength;
    uint8_t connectedNotified, disconnectNotified, closeAfterWrite;
    uint32_t sessionId;
    uint8_t controlPayload[125];
  };
  struct ClientContext {
    using WebSocketScratch = FLProgNetworkHttpServer::WebSocketScratch;
    uint8_t state = 0;
    struct Flash { const uint8_t *data; uint32_t length; uint32_t offset; };
    union { char line[256]; WebSocketScratch websocket; Flash flash; };
    bool websocketUpgradePending = false;
    uint32_t lastActivityAt = 0;
    char uri[192]{}; char host[96]{}; char contentType[128]{};
    bool hostSeen = false, originSeen = false;
    uint8_t headerCount = 0, error = 0;
    uint32_t contentLength = 0; bool contentLengthSeen = false;
    uint8_t method = FLPROG_WEB_SERVER_GET, httpMajor = 1, httpMinor = 1;
    FLProgNetworkHttpServerPair headers[FLPROG_HTTP_SERVER_MAX_HEADERS]{};
    char response[2049]{}; uint16_t responseLength = 0, responseOffset = 0;
    bool responseOverflow = false; uint8_t responseStructured = 0;
    uint8_t body[1025]{};
    ClientContext() : line{} {}
  };
  Handler *_handlers = nullptr;
  uint8_t _handlerCapacity = 0, _handlerCount = 0, _registrationError = 0;
  FLProgNetworkHttpServer *_legacyGroupMaster = nullptr;
  uint32_t _nextWebSocketSession = 0;
  uint32_t disconnectEvents = 0;
  uint32_t connectEvents = 0, textEvents = 0, _responseCount = 0;
  uint8_t _clientCapacity = 0, _maxClients = 2;
  ClientContext *_clients = nullptr;
  using Validator = bool (*)(FLProgNetworkHttpServer *, const char *, const char *);
  Validator _webSocketRequestValidator = nullptr;
  uint32_t _requestCount = 0;
  uint16_t _events = 0, _writeBudget = 4; uint32_t _requestTimeoutMs = 5000;
  bool _legacyAutoStart = false, _browserHeaderCompatibility = false, _webSocketEnabled = true;
  std::string lastText;
  uint8_t error() const { return _registrationError; }
  uint8_t registrationError() const { return _registrationError; }
  static uint8_t getHttpMethodCode(const char *name) { return name && std::strcmp(name, "GET") == 0 ? 1 : FLPROG_WEB_SERVER_UNKNOWN; }
  void notifyWebSocket(uint32_t, uint8_t event, const uint8_t *payload, uint16_t length) {
    if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT) ++disconnectEvents;
    if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT) ++connectEvents;
    if (event == FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT) { ++textEvents; lastText.assign(reinterpret_cast<const char *>(payload), length); }
  }
  bool queueWebSocketFrame(ClientContext &, uint8_t, const uint8_t *, uint16_t) { return true; }
  bool finishWebSocketFrame(uint8_t, FLProgNetworkTcpServerClient &, ClientContext &);
  bool consumeWebSocketByte(uint8_t, FLProgNetworkTcpServerClient &, ClientContext &, uint8_t);
  void flushResponse(uint8_t, FLProgNetworkTcpServerClient &, ClientContext &);
  bool parseHeaderLine(ClientContext &);
  bool acceptWebSocketUpgrade(uint8_t, ClientContext &);
  bool hasWebSocketHeader(const ClientContext &, uint8_t) const;
  void queueProtocolError(uint8_t, ClientContext &, int status, uint8_t error);
  bool isWebSocketRoute(const char *uri) const { return _webSocketEnabled && std::strcmp(uri, "/ws") == 0; }
  bool appendResponseProgmem(ClientContext &, const char *, size_t) { return false; }
  bool addHandler(const char *, FLProgNetworkHttpServerCallback, uint8_t);
  bool addHandler(const char *, FLProgNetworkHttpServerCallback, const char *);
  void notifyWebSocketDisconnect(uint8_t, ClientContext &);
  bool equalsIgnoreCase(const char *, const char *);
  void copyBounded(char *, size_t, const char *);
  bool parseUnsigned(const char *value, uint32_t &out) { if (!value || !*value) return false; out = 0; while (*value >= '0' && *value <= '9') out = out * 10 + (*value++ - '0'); return *value == 0; }
};
static uint32_t millis() { return 1; }
static bool wsValidUtf8(const uint8_t *data, uint16_t length) {
  for (uint16_t i = 0; i < length; ++i) if (data[i] >= 0x80) return false;
  return true;
}
static bool wsValidCloseCode(uint16_t code) { return code >= 1000 && code < 5000; }
void FLProgNetworkHttpServer::queueProtocolError(uint8_t, ClientContext &ctx, int status, uint8_t error) {
  (void)error; const int n = std::snprintf(ctx.response, sizeof(ctx.response), "HTTP/1.1 %03d Test\r\n\r\n", status);
  assert(n > 0); ctx.responseLength = static_cast<uint16_t>(n); ctx.responseOffset = 0;
  ctx.responseStructured = 0; ctx.state = FLPROG_HTTP_SERVER_STATE_SENDING;
}
`;
    const testTail = String.raw`
void first(FLProgNetworkHttpServer *) {}
void second(FLProgNetworkHttpServer *) {}
int main() {
  FLProgNetworkHttpServer server;
  for (uint8_t i = 0; i < 20; ++i) {
    char route[24]; std::snprintf(route, sizeof(route), "page%u", i);
    assert(server.addHandler(route, first, 1));
  }
  assert(server._handlerCount == 20);
  for (uint8_t i = 0; i < 20; ++i) {
    char route[24]; std::snprintf(route, sizeof(route), "/page%u", i);
    assert(server.addHandler(route, second, 1));
  }
  assert(server._handlerCount == 20); // normalized duplicates preserve the first callback
  assert(server._handlers[0].callback == first);
  for (uint8_t i = 20; i < 32; ++i) {
    char route[24]; std::snprintf(route, sizeof(route), "page%u", i);
    assert(server.addHandler(route, first, 1));
  }
  assert(!server.addHandler("overflow", first, 1));
  assert(server.error() == FLPROG_HTTP_SERVER_REGISTER_CAPACITY);
  assert(!server.addHandler("/brew", first, "BREW"));
  assert(server.error() == FLPROG_HTTP_SERVER_REGISTER_INVALID);

  FLProgNetworkHttpServer::ClientContext context{};
  context.state = FLPROG_HTTP_SERVER_STATE_WEBSOCKET;
  context.websocket.connectedNotified = 1;
  context.websocket.sessionId = 77;
  server.notifyWebSocketDisconnect(0, context);
  server.notifyWebSocketDisconnect(0, context);
  assert(context.websocket.disconnectNotified == 1);
  assert(context.websocket.phase == WS_STATE_CLOSING);
  assert(server.disconnectEvents == 1);

  FLProgNetworkHttpServer &owner = server;
  FLProgNetworkHttpServer::ClientContext clients[2];
  owner._clients = clients;
  owner._clientCapacity = 2;
  auto &ctx = clients[0];
  ctx.state = FLPROG_HTTP_SERVER_STATE_REQUEST_LINE;
  ctx.hostSeen = true; std::strcpy(ctx.host, "server.example.com");
  std::strcpy(ctx.headers[0].value, "websocket");
  std::strcpy(ctx.headers[1].value, "keep-alive, Upgrade");
  std::strcpy(ctx.headers[2].value, "dGhlIHNhbXBsZSBub25jZQ==");
  std::strcpy(ctx.headers[3].value, "13");
  ctx.headerCount = 4;
  std::memset(&ctx.websocket, 0xA5, sizeof(ctx.websocket));
  FLProgNetworkHttpServer::ClientContext missingHost{};
  std::strcpy(missingHost.headers[0].value, "websocket");
  std::strcpy(missingHost.headers[1].value, "Upgrade");
  std::strcpy(missingHost.headers[2].value, "dGhlIHNhbXBsZSBub25jZQ==");
  std::strcpy(missingHost.headers[3].value, "13"); missingHost.headerCount = 4;
  assert(!owner.acceptWebSocketUpgrade(1, missingHost));
  assert(std::strncmp(missingHost.response, "HTTP/1.1 400", 12) == 0);
  assert(owner.acceptWebSocketUpgrade(0, ctx));
  assert(ctx.websocket.headerStep == 0xA5); // untouched until all 101 bytes drain
  const std::string expectedHandshake =
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n";
  FLProgNetworkTcpServerClient wsClient; wsClient.maxWrite = 7; owner._writeBudget = 7;
  while (owner.connectEvents == 0) {
    owner.flushResponse(0, wsClient, ctx);
    if (owner.connectEvents == 0) assert(wsClient.output.size() <= expectedHandshake.size());
    else assert(wsClient.output == expectedHandshake);
  }
  assert(wsClient.output == expectedHandshake);
  assert(ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET);
  assert(ctx.websocket.sessionId == 1);
  assert(ctx.websocket.phase == 2 && ctx.websocket.connectedNotified == 1);
  assert(ctx.websocket.headerStep == 0 && ctx.websocket.maskRead == 0);
  assert(ctx.websocket.frameLength == 0 && ctx.websocket.messageLength == 0);
  for (uint8_t b : ctx.websocket.mask) assert(b == 0);
  for (uint8_t b : ctx.websocket.controlPayload) assert(b == 0);

  // The first masked TEXT frame after CONNECT is parsed by the production byte parser.
  const uint8_t mask[4] = {0x11, 0x22, 0x33, 0x44};
  const uint8_t payload[2] = {'H', 'i'};
  const uint8_t frame[] = {0x81, 0x82, mask[0], mask[1], mask[2], mask[3],
      static_cast<uint8_t>(payload[0] ^ mask[0]), static_cast<uint8_t>(payload[1] ^ mask[1])};
  for (uint8_t byte : frame) assert(owner.consumeWebSocketByte(0, wsClient, ctx, byte));
  assert(owner.textEvents == 1 && owner.lastText == "Hi");
  assert(ctx.websocket.headerStep == 0 && ctx.websocket.messageLength == 0);

  // A second WS session is refused to keep one slot available for ordinary HTTP.
  auto &secondWs = clients[1];
  secondWs.hostSeen = true; std::strcpy(secondWs.host, "server.example.com");
  std::strcpy(secondWs.headers[0].value, "websocket");
  std::strcpy(secondWs.headers[1].value, "Upgrade");
  std::strcpy(secondWs.headers[2].value, "dGhlIHNhbXBsZSBub25jZQ==");
  std::strcpy(secondWs.headers[3].value, "13"); secondWs.headerCount = 4;
  assert(!owner.acceptWebSocketUpgrade(1, secondWs));
  assert(std::strncmp(secondWs.response, "HTTP/1.1 503", 12) == 0);
  assert(!secondWs.websocketUpgradePending);

  // Ordinary HTTP response flushing must not promote dirty scratch bytes to CONNECT.
  FLProgNetworkHttpServer::ClientContext http{};
  std::strcpy(http.uri, "/");
  owner._browserHeaderCompatibility = true;
  char longValue[61]; std::memset(longValue, 'x', 60); longValue[60] = 0;
  for (uint8_t i = 0; i < 20; ++i) {
    std::snprintf(http.line, sizeof(http.line), "X-Optional-%u: %s", i, longValue);
    assert(owner.parseHeaderLine(http));
  }
  assert(http.headerCount == FLPROG_HTTP_SERVER_MAX_HEADERS);
  std::strcpy(http.line, "Host: panel.local");
  assert(owner.parseHeaderLine(http));
  assert(http.hostSeen && std::strcmp(http.host, "panel.local") == 0);
  assert(http.websocket.phase != 0); // the HTTP line bytes overlap scratch in production
  const char response[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
  std::memcpy(http.response, response, sizeof(response) - 1);
  http.responseLength = static_cast<uint16_t>(sizeof(response) - 1);
  http.state = FLPROG_HTTP_SERVER_STATE_SENDING;
  http.websocketUpgradePending = false;
  FLProgNetworkTcpServerClient httpClient;
  const uint32_t connectsBeforeHttp = owner.connectEvents;
  while (http.state == FLPROG_HTTP_SERVER_STATE_SENDING) owner.flushResponse(0, httpClient, http);
  assert(http.state == FLPROG_HTTP_SERVER_STATE_CLOSING && httpClient.closed);
  assert(owner.connectEvents == connectsBeforeHttp && connectsBeforeHttp == 1);
  std::cout << "PASS HTTP27 production excerpts\\n";
}
`;
    const source = prelude + '\n' + wsToken + '\n' + wsHasToken + '\n' + wsB64Value + '\n' + wsValidKey + '\n' + wsSha + '\n' + wsB64Encode + '\n' + equals + '\n' + copy + '\n' + route + '\n' + methodName + '\n' + parseHeaders + '\n' + hasWsHeader + '\n' + accept + '\n' + disconnect + '\n' + consume + '\n' + finish + '\n' + flush + '\n' + testTail;
    fs.writeFileSync(cppPath, source, 'utf8');
    fs.writeFileSync(batchPath, [
      '@echo off',
      `cd /d "${temp}"`,
      `call "${vsDevCmd}" >nul`,
      'if errorlevel 1 exit /b 1',
      `"${clExe}" /nologo /EHsc /std:c++17 /utf-8 "${cppPath}" /Fo:"${path.join(temp, 'http27_host.obj')}" /Fe:"${exePath}"`,
      'if errorlevel 1 exit /b 1',
      `"${exePath}"`,
      'exit /b %errorlevel%', ''
    ].join('\r\n'), 'utf8');
    const result = spawnSync('cmd.exe', ['/d', '/c', batchPath], { encoding: 'utf8', windowsHide: true, timeout: 30000 });
    assert.equal(result.status, 0, `${result.stdout || ''}\n${result.stderr || ''}`);
    assert.match(result.stdout, /PASS HTTP27 production excerpts/);
  } finally {
    fs.rmSync(temp, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 });
  }
});
