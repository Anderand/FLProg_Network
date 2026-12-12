'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const hostHarness = path.join(__dirname, 'fixtures', 'http28_loopback_harness.js');
const stress = process.env.FLPROG_HTTP_LOOPBACK_STRESS === '1';
const timeoutRecovery = process.env.FLPROG_HTTP_LOOPBACK_TIMEOUT === '1';
if (stress && timeoutRecovery) throw new Error('stress and timeout modes are mutually exclusive');

test(stress ? 'HTTP/WebSocket long loopback acceptance' : timeoutRecovery ? 'stalled-frame timeout recovery' : 'HTTP/WebSocket short loopback acceptance', {
  timeout: stress ? 90000 : 40000
}, () => {
  assert.ok(fs.existsSync(hostHarness), `missing host harness: ${hostHarness}`);
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'http28-loopback-'));
  try {
    const modeArgs = stress ? ['--stress'] : timeoutRecovery ? ['--timeout'] : [];
    const result = spawnSync(process.execPath, [hostHarness, ...modeArgs], {
      cwd: temp,
      encoding: 'utf8',
      windowsHide: true,
      timeout: stress ? 75000 : 35000,
      maxBuffer: 2 * 1024 * 1024,
      env: { ...process.env, FLPROG_HTTP_LOOPBACK_BUILD_DIR: temp }
    });
    assert.equal(result.error, undefined, result.error && result.error.message);
    assert.equal(result.status, 0, `${result.stdout}\n${result.stderr}`);
    if (stress) {
      assert.match(result.stdout, /stress passed: cycles=24 text=120 binary=12 http=9/);
      assert.match(result.stdout, /connect=24 disconnect=24 text=120 binary=12/);
      assert.doesNotMatch(result.stderr, /slot=\d+|after state=/);
    } else if (timeoutRecovery) {
      assert.match(result.stdout, /timeout recovery passed: partialFrame=0x81 timeoutMs=300 observed=\d+/);
      assert.match(result.stdout, /connect=2 disconnect=2 text=2 binary=0/);
    } else {
      assert.match(result.stdout, /five back-to-back HTTP requests while WS active/);
      assert.match(result.stdout, /reconnect and echo/);
    }
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
});
