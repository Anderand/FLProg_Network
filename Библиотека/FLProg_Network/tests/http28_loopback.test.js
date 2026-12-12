'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const hostHarness = path.join(__dirname, 'fixtures', 'http28_loopback_harness.js');

test('dev28 HTTP and WebSocket loopback acceptance', { timeout: 40000 }, () => {
  assert.ok(fs.existsSync(hostHarness), `missing host harness: ${hostHarness}`);
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'http28-loopback-'));
  try {
    const result = spawnSync(process.execPath, [hostHarness], {
      cwd: temp,
      encoding: 'utf8',
      windowsHide: true,
      timeout: 35000,
      maxBuffer: 2 * 1024 * 1024,
      env: { ...process.env, FLPROG_HTTP_LOOPBACK_BUILD_DIR: temp }
    });
    assert.equal(result.error, undefined, result.error && result.error.message);
    assert.equal(result.status, 0, `${result.stdout}\n${result.stderr}`);
    assert.match(result.stdout, /five back-to-back HTTP requests while WS active/);
    assert.match(result.stdout, /reconnect and echo/);
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
});
