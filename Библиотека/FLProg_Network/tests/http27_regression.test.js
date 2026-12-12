'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const root = path.join(__dirname, '..');
const read = (name) => fs.readFileSync(path.join(root, name), 'utf8');
const cpp = read('src/service/flprogNetworkHttpServer.cpp');
const h = read('src/service/flprogNetworkHttpServer.h');

function bodyOf(signature) {
  const start = cpp.indexOf(signature);
  assert.notEqual(start, -1, `missing production function: ${signature}`);
  const open = cpp.indexOf('{', start);
  let depth = 0;
  for (let i = open; i < cpp.length; i++) {
    if (cpp[i] === '{') depth++;
    else if (cpp[i] === '}' && --depth === 0) return cpp.slice(open + 1, i);
  }
  assert.fail(`unclosed production function: ${signature}`);
}

test('101 completion initializes a fresh WS session only after the response drains', () => {
  const ctx = h.match(/uint8_t websocketUpgradePending;([\s\S]*?)union\s*\{/);
  assert.ok(ctx, 'pending-upgrade flag must be outside the HTTP/WS union');
  const accept = bodyOf('bool FLProgNetworkHttpServer::acceptWebSocketUpgrade(');
  assert.match(accept, /ctx\.websocketUpgradePending\s*=\s*1/);
  assert.doesNotMatch(accept, /ctx\.websocket\./);
  const flush = bodyOf('void FLProgNetworkHttpServer::flushResponse(');
  const drain = flush.indexOf('if (ctx.responseOffset >= ctx.responseLength)');
  const reset = flush.indexOf('memset(&ctx.websocket, 0, sizeof(ctx.websocket))');
  const session = flush.indexOf('ctx.websocket.sessionId = _nextWebSocketSession');
  const connect = flush.indexOf('FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT');
  assert.ok(drain >= 0 && reset > drain && session > reset && connect > session);
});

test('HTTP parsing stops while 101 is pending; pipelined first frame follows the drained handshake', () => {
  const feed = bodyOf('bool FLProgNetworkHttpServer::feedByte(');
  assert.match(feed, /ctx\.state != FLPROG_HTTP_SERVER_STATE_REQUEST_LINE[\s\S]*?ctx\.state != FLPROG_HTTP_SERVER_STATE_HEADERS/);
  const process = bodyOf('void FLProgNetworkHttpServer::processInput(');
  assert.match(process, /ctx\.state != FLPROG_HTTP_SERVER_STATE_SENDING/);
  const update = bodyOf('void FLProgNetworkHttpServer::updateClient(');
  assert.ok(update.indexOf('ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET') < update.indexOf('processWebSocket(slot, client, ctx)'));
});

test('disconnect callback is guarded and TCP slot generations reset stale sessions once', () => {
  const disconnect = bodyOf('void FLProgNetworkHttpServer::notifyWebSocketDisconnect(');
  assert.match(disconnect, /!ctx\.websocket\.disconnectNotified/);
  assert.ok(disconnect.indexOf('disconnectNotified = 1') < disconnect.indexOf('notifyWebSocket('));
  const pool = bodyOf('void FLProgNetworkHttpServer::pool()');
  assert.match(pool, /client == nullptr \|\| !client->active\(\) \|\| client->acceptedAt\(\) != ctx\.observedAcceptedAt/);
  assert.match(pool, /notifyWebSocketDisconnect\(i, ctx\);\s*resetContext\(ctx, false\)/);
});

test('Host and optional Origin policy are checked before upgrade, independently of optional header storage', () => {
  const headers = bodyOf('bool FLProgNetworkHttpServer::parseHeaderLine(');
  assert.match(headers, /ctx\.hostSeen \|\| valueLength > FLPROG_HTTP_SERVER_MAX_HOST_LENGTH/);
  assert.match(headers, /ctx\.originSeen = true/);
  const accept = bodyOf('bool FLProgNetworkHttpServer::acceptWebSocketUpgrade(');
  assert.match(accept, /!ctx\.hostSeen \|\| ctx\.host\[0\] == 0/);
  assert.match(accept, /_webSocketRequestValidator\(this, ctx\.host, ctx\.originSeen \? ctx\.contentType : nullptr\)/);
  assert.match(accept, /queueProtocolError\(clientId, ctx, 403/);
});

test('shared listeners use free contexts and reserve a normal HTTP slot for WebSocket', () => {
  const pool = bodyOf('void FLProgNetworkHttpServer::pool()');
  assert.match(pool, /listenerClients\[listenerCount\+\+\] = _maxClients/);
  assert.match(pool, /if \(!claimed\[i\]\) \{ contextIndex = \(int8_t\)i; break; \}/);
  const accept = bodyOf('bool FLProgNetworkHttpServer::acceptWebSocketUpgrade(');
  assert.match(accept, /activeWebSockets >= \(uint8_t\)\(_clientCapacity - 1U\)/);
  assert.match(cpp, /beginChild\(\*_legacyNetwork, secondaryPort, secondaryRoute, _maxClients\)/);
  assert.match(cpp, /beginChild\(network, _port, routeValue, _maxClients\)/);
});

test('small HTTP profiles remain buildable without WebSocket and registration failures are reported', () => {
  assert.match(h, /#ifndef FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET[\s\S]*?#define FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET 1/);
  const addWs = bodyOf('bool FLProgNetworkHttpServer::addWebSocketHandler(');
  assert.match(addWs, /FLPROG_HTTP_SERVER_MAX_CLIENTS < 2[\s\S]*?REGISTER_WEBSOCKET_UNAVAILABLE/);
  assert.match(addWs, /FLPROG_HTTP_SERVER_MAX_HEADERS < 4[\s\S]*?REGISTER_WEBSOCKET_UNAVAILABLE/);
  const update = bodyOf('void FLProgNetworkHttpServer::updateClient(');
  assert.match(update, /#if FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET\s+processWebSocket/);
  assert.match(cpp, /Handler \*replacement = new \(std::nothrow\) Handler\[capacity\]/);
  assert.match(cpp, /_registrationError = FLPROG_HTTP_SERVER_REGISTER_MEMORY/);
  assert.match(read('examples/WebSocket_Echo/WebSocket_Echo.ino'), /registrationError\(\)/);
});
