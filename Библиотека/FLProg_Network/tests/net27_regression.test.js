'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const read = (name) => fs.readFileSync(path.join(__dirname, '..', name), 'utf8');
const ota = read('src/service/flprogNetworkOtaWiznet.cpp');
const tcp = read('src/tcp/flprogEthernetServer.cpp');
const dhcp = read('src/protocol/flprogNetworkDhcp.cpp');
const arbiterH = read('src/hardware/flprogSpiArbiter.h');
const arbiterCpp = read('src/hardware/flprogSpiArbiter.cpp');
const networkHeader = read('src/flprogNetwork.h');
const networkCpp = read('src/flprogNetwork.cpp');

test('Wiznet OTA has bounded waits and only aborts an Update it owns', () => {
  assert.match(ota, /WIZNET_OTA_AUTH_TIMEOUT_MS\s*=\s*30000UL/);
  assert.match(ota, /WIZNET_OTA_CONNECT_TIMEOUT_MS\s*=\s*20000UL/);
  assert.match(ota, /WIZNET_OTA_PROGRESS_TIMEOUT_MS\s*=\s*15000UL/);
  assert.match(ota, /_client->clientError\(\)\s*!=\s*FLPROG_TCP_CLIENT_ERROR_NONE/);
  assert.match(ota, /_client->state\(\)\s*==\s*FLPROG_SOCKET_STATE_ERROR/);
  assert.match(ota, /_ownsUpdate\s*=\s*true/);
  assert.match(ota, /if\s*\(_ownsUpdate\)\s*\{\s*Update\.abort\(\)/);
  assert.doesNotMatch(ota, /if\s*\(_updating\s*\|\|\s*Update\.isRunning\(\)\)/);
  assert.match(ota, /_state\s*==\s*WIZNET_OTA_RESTART[\s\S]*?FLProgNetworkInterface \*network/);
  assert.match(ota, /WIZNET_OTA_PROGRESS_TIMEOUT_MS[\s\S]*?_client->available\(\)/);
});

test('legacy TCP readiness is based on listener health without requiring a client', () => {
  const block = tcp.match(/uint8_t FLProgEthernetServer::connected\(\)([\s\S]*?)\nuint8_t FLProgEthernetServer::pool\(\)/);
  assert.ok(block);
  assert.match(block[1], /if\s*\(client\s*==\s*nullptr\)[\s\S]*?_status\s*=\s*FLPROG_READY_STATUS/);
  const noClient = block[1].match(/if\s*\(client\s*==\s*nullptr\)\s*\{([\s\S]*?)\n    \}/);
  assert.ok(noClient);
  assert.match(noClient[1], /_server\.serverError\(\)\s*!=\s*FLPROG_TCP_SERVER_ERROR_NONE/);
  assert.match(noClient[1], /if\s*\(!_server\.listening\(\)\)/);
  assert.match(block[1], /An accepted W5500 client[\s\S]*?return 1/);
});

test('DHCP lease age accumulates across millis wrap-sized intervals and keeps ms remainder', () => {
  assert.match(dhcp, /sampleLeaseAge\(now\)/);
  assert.match(dhcp, /_leaseAgeSeconds\s*\+=\s*wholeSeconds/);
  assert.match(dhcp, /_leaseAgeLastSample\s*\+=\s*wholeSeconds\s*\*\s*1000UL/);
  assert.doesNotMatch(dhcp, /uint64_t withRemainder/);
  // Model the same modulo-32-bit short-interval accumulation for a 120-day lease.
  let seconds = 0;
  let now = 0;
  let lastSample = 0;
  const maxSample = 24 * 60 * 60 * 1000 + 137;
  const total = 120 * 24 * 60 * 60 * 1000;
  for (let elapsed = 0; elapsed < total;) {
    const step = Math.min(maxSample, total - elapsed);
    now = (now + step) >>> 0;
    const delta = (now - lastSample) >>> 0;
    const wholeSeconds = Math.floor(delta / 1000);
    seconds += wholeSeconds;
    lastSample = (lastSample + wholeSeconds * 1000) >>> 0;
    elapsed += step;
  }
  seconds += Math.floor(((now - lastSample) >>> 0) / 1000);
  assert.equal(seconds, Math.floor(total / 1000));
});

test('SPI invalid bus IDs do not normalize into bus zero; 255 retains default semantics', () => {
  assert.match(arbiterH, /bus\s*==\s*255\s*\?\s*0\s*:\s*\(\(bus\s*<\s*BUS_COUNT\)\s*\?\s*bus\s*:\s*255\)/);
  assert.match(arbiterCpp, /if\s*\(index\s*>=\s*BUS_COUNT\)\s*\{\s*return false;/);
  assert.match(arbiterCpp, /if\s*\(index\s*>=\s*BUS_COUNT\)\s*\{\s*return true;/);
  assert.match(networkHeader, /other[\s\S]*?use polling, which may miss a same-count client replacement/);
  assert.match(networkCpp, /WiFi\.onEvent\(flprogNetworkApStationEvent\)/);
  assert.match(networkCpp, /event == ARDUINO_EVENT_WIFI_AP_STACONNECTED/);
  assert.match(networkCpp, /onSoftAPModeStationConnected/);
  assert.match(networkCpp, /std::memory_order_relaxed/);
  assert.match(networkCpp, /_apEventTelemetryEnabled[\s\S]*?else if \(stations > _apStationCount\)/);
});
