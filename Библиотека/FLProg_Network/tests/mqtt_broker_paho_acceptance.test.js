'use strict';
const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const os=require('node:os');
const path=require('node:path');
const {spawn,spawnSync}=require('node:child_process');
const net=require('node:net');
const dir=__dirname;
const vs='C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\Common7\\Tools\\VsDevCmd.bat';
const cl='C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';
const python='C:\\Windows\\py.exe';
const paho='C:\\Users\\user\\AppData\\Local\\Temp\\flp_broker_client_paho21';
const sleep=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function freePort(){
  const s=net.createServer();
  await new Promise((resolve,reject)=>s.once('error',reject).listen(0,'127.0.0.1',resolve));
  const port=s.address().port;
  await new Promise(resolve=>s.close(resolve));
  return port;
}

test('dev.23 broker interoperates with Paho clients over localhost TCP',{
  skip:!fs.existsSync(cl)||!fs.existsSync(vs)||!fs.existsSync(python)||!fs.existsSync(path.join(paho,'paho')),
  timeout:35000
},async()=>{
  const temp=fs.mkdtempSync(path.join(os.tmpdir(),'flprog-dev23-mqtt-paho-'));
  let server;
  try {
    const exe=path.join(temp,'broker-paho-fixture.exe');
    const batch=path.join(temp,'build.cmd');
    const source=path.join(dir,'mqtt_broker_paho_tcp_fixture.cpp');
    fs.writeFileSync(batch,[
      '@echo off',`cd /d "${dir}"`,`call "${vs}" -no_logo -arch=x64 >nul`,'if errorlevel 1 exit /b 1',
      `"${cl}" /nologo /EHsc /std:c++17 /utf-8 "${source}" /Fo:"${path.join(temp,'mqtt_broker_paho_tcp_fixture.obj')}" /Fe:"${exe}" /link Ws2_32.lib`,'if errorlevel 1 exit /b 1',''
    ].join('\r\n'),'utf8');
    const build=spawnSync('cmd.exe',['/d','/c',batch],{encoding:'utf8',windowsHide:true,timeout:30000});
    assert.equal(build.status,0,`${build.stdout||''}\n${build.stderr||''}`);
    const port=await freePort();
    server=spawn(exe,[String(port)],{windowsHide:true,stdio:'ignore'});
    await sleep(500);
    const result=spawnSync(python,['-3',path.join(dir,'mqtt_broker_paho_acceptance.py'),String(port)],{
      encoding:'utf8',windowsHide:true,timeout:15000,
      env:{...process.env,PYTHONPATH:paho}
    });
    assert.equal(result.status,0,`${result.stdout||''}\n${result.stderr||''}`);
    assert.match(result.stdout,/PASS Paho TCP/);
  } finally {
    if(server&&!server.killed) server.kill();
    await sleep(200);
    fs.rmSync(temp,{recursive:true,force:true,maxRetries:5,retryDelay:100});
  }
});
