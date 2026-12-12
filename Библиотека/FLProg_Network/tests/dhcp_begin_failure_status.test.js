'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const source = fs.readFileSync(
  path.join(__dirname, '..', 'src', 'flprogNetwork.cpp'),
  'utf8'
);

test('failed Wiznet DHCP begin propagates an interface error', () => {
  const start = source.match(
    /void FLProgNetworkInterface::startEthernet\(\)([\s\S]*?)\nvoid FLProgNetworkInterface::startRmii\(\)/
  );
  assert.ok(start, 'startEthernet implementation is present');
  assert.match(
    start[1],
    /if\s*\(!wiznetDhcpRef\(\)\.begin\(\*this\)\)\s*\{\s*_error\s*=\s*FLPROG_NETWORK_ETHERNET_DHCP_ERROR;\s*return;\s*\}/
  );
});

test('failed DHCP state remains visible during Ethernet updates', () => {
  const update = source.match(
    /void FLProgNetworkInterface::updateEthernet\(\)([\s\S]*?)\nvoid FLProgNetworkInterface::updateActiveInterface\(\)/
  );
  assert.ok(update, 'updateEthernet implementation is present');
  assert.match(
    update[1],
    /if\s*\(wiznetDhcpRef\(\)\.failed\(\)\)\s*\{[\s\S]*?_error\s*=\s*FLPROG_NETWORK_ETHERNET_DHCP_ERROR;\s*return;/
  );
});
