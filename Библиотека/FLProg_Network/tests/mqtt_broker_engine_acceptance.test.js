'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const testsDir = __dirname;
const vsDevCmd = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\Common7\\Tools\\VsDevCmd.bat';
const clExe = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';

test('dev.23 MQTT broker engine passes parser/auth/retention/client lifecycle acceptance', {
  skip: !fs.existsSync(clExe) || !fs.existsSync(vsDevCmd)
}, () => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'flprog-dev23-mqtt-engine-'));
  try {
    const source = path.join(testsDir, 'mqtt_broker_engine_acceptance.cpp');
    const executable = path.join(temp, 'mqtt-broker-engine-acceptance.exe');
    const batch = path.join(temp, 'compile-and-run.cmd');
    fs.writeFileSync(batch, [
      '@echo off',
      `cd /d "${testsDir}"`,
      `call "${vsDevCmd}" -no_logo -arch=x64 >nul`,
      'if errorlevel 1 exit /b 1',
      `"${clExe}" /nologo /EHsc /std:c++17 /utf-8 "${source}" /Fo:"${path.join(temp, 'mqtt_broker_engine_acceptance.obj')}" /Fe:"${executable}"`,
      'if errorlevel 1 exit /b 1',
      `"${executable}"`,
      'exit /b %errorlevel%', ''
    ].join('\r\n'), 'utf8');
    const result = spawnSync('cmd.exe', ['/d', '/c', batch], { encoding: 'utf8', windowsHide: true, timeout: 30000 });
    assert.equal(result.status, 0, `${result.stdout || ''}\n${result.stderr || ''}`);
    assert.match(result.stdout, /PASS dev23 broker engine/);
  } finally {
    fs.rmSync(temp, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 });
  }
});
