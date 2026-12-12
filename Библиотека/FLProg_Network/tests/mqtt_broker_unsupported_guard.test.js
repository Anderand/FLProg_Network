'use strict';
const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const os=require('node:os');
const path=require('node:path');
const {spawnSync}=require('node:child_process');
const library=path.resolve(__dirname,'..');
const cli='C:\\f985\\FLProg\\bin\\Arduino_Cli\\tools\\arduino-cli\\arduino-cli.exe';
const config='C:\\f985\\FLProg\\bin\\Arduino_Cli\\config\\arduino-cli.json';
test('optional MQTT broker header rejects AVR-Lite with a clear unsupported-platform guard',{
  skip:!fs.existsSync(cli)||!fs.existsSync(config),timeout:90000
},()=>{
  const temp=fs.mkdtempSync(path.join(os.tmpdir(),'flprog-dev23-mqtt-avrlite-'));
  try {
    const libs=path.join(temp,'libraries');fs.mkdirSync(libs);
    const copy=path.join(libs,'FLProg_Network');
    fs.cpSync(library,copy,{recursive:true});
    // Minimal Ethernet API stub lets the AVR-Lite network header parse without
    // requiring a hardware library. The broker header must then reject this
    // target explicitly with its platform-guard diagnostic.
    const ethernet=path.join(libs,'Ethernet');
    fs.mkdirSync(path.join(ethernet,'src'),{recursive:true});
    fs.writeFileSync(path.join(ethernet,'library.properties'),'name=Ethernet\nversion=0.0.1\narchitectures=*\n');
    fs.writeFileSync(path.join(ethernet,'src','Ethernet.h'),[
      '#pragma once','#include <Arduino.h>',
      'enum { EthernetNoHardware=0, LinkOFF=2, Unknown=255 };',
      'class StubEthernet { public: void init(uint8_t) {} int begin(uint8_t*,unsigned long=0,unsigned long=0){return 1;} void begin(uint8_t*,IPAddress,IPAddress,IPAddress,IPAddress){} int maintain(){return 0;} IPAddress localIP(){return IPAddress(1,2,3,4);} void setLocalIP(IPAddress){} int hardwareStatus(){return 1;} int linkStatus(){return 1;} };',
      'static StubEthernet Ethernet;',''
    ].join('\n'));
    const result=spawnSync(cli,[
      'compile','--config-file',config,'--fqbn','arduino:avr:uno',
      '--libraries',libs,'--output-dir',path.join(temp,'build'),
      path.join(__dirname,'MqttBrokerUnsupportedGuard')
    ],{encoding:'utf8',windowsHide:true,timeout:85000});
    const output=`${result.stdout||''}\n${result.stderr||''}`;
    assert.notEqual(result.status,0,`AVR-Lite unexpectedly compiled broker header\n${output}`);
    assert.match(output,/FLProg_Network MQTT broker service supports ESP32, ESP8266, RP2040, STM32, and full AVR builds only/);
  } finally { fs.rmSync(temp,{recursive:true,force:true,maxRetries:5,retryDelay:100}); }
});
