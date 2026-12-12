'use strict';
const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const os=require('node:os');
const path=require('node:path');
const {spawnSync}=require('node:child_process');
const dir=__dirname;
const vs='C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\Common7\\Tools\\VsDevCmd.bat';
const cl='C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';
test('dev.23 MQTT QoS1/2 handshakes, dedupe, retries, retained QoS and wildcard delivery', {skip:!fs.existsSync(vs)||!fs.existsSync(cl)},()=>{
  const temp=fs.mkdtempSync(path.join(os.tmpdir(),'flprog-dev23-mqtt-qos12-'));
  try {
    const exe=path.join(temp,'mqtt-qos12.exe');
    const batch=path.join(temp,'run.cmd');
    const src=path.join(dir,'mqtt_broker_qos12_acceptance.cpp');
    fs.writeFileSync(batch,[
      '@echo off',`cd /d "${dir}"`,`call "${vs}" -no_logo -arch=x64 >nul`,'if errorlevel 1 exit /b 1',
      `"${cl}" /nologo /EHsc /std:c++17 /utf-8 "${src}" /Fo:"${path.join(temp,'mqtt_broker_qos12_acceptance.obj')}" /Fe:"${exe}"`,'if errorlevel 1 exit /b 1',
      `"${exe}"`,'exit /b %errorlevel%',''
    ].join('\r\n'),'utf8');
    const result=spawnSync('cmd.exe',['/d','/c',batch],{encoding:'utf8',windowsHide:true,timeout:30000});
    assert.equal(result.status,0,`${result.stdout||''}\n${result.stderr||''}`);
    assert.match(result.stdout,/PASS dev23 MQTT QoS1\/2/);
  } finally { fs.rmSync(temp,{recursive:true,force:true,maxRetries:5,retryDelay:100}); }
});
