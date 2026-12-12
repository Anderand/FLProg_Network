'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const { spawnSync } = require('node:child_process');

const root = path.resolve(__dirname, '..', 'FLProg_Network');
const source = fs.readFileSync(path.join(root, 'src', 'service', 'flprogNetworkHttpServer.cpp'), 'utf8').replace(/\r/g, '');
function extract(signature, from = 0) {
  const at = source.indexOf(signature, from);
  assert.notEqual(at, -1, `missing actual method ${signature}`);
  const open = source.indexOf('{', at);
  let depth = 0;
  for (let i = open; i < source.length; i++) {
    if (source[i] === '{') depth++;
    else if (source[i] === '}' && --depth === 0) return source.slice(at, i + 1);
  }
  throw new Error(`unclosed actual method ${signature}`);
}

test('actual HTTP route registration honors capacity, service exhaustion, and idempotency', { timeout: 30000 }, () => {
  const temp = fs.mkdtempSync(path.join(__dirname, '.routes-'));
  try {
    const cpp = path.join(temp, 'routes.cpp');
    const exe = path.join(temp, 'routes.exe');
    const batch = path.join(temp, 'build.cmd');
    const src = [
      '#include <cstdint>', '#include <cstdio>', '#include <cstring>', '#include <new>',
      '#define FLPROG_HTTP_SERVER_MAX_URI_LENGTH 191U',
      '#define FLPROG_HTTP_SERVER_MAX_HANDLERS 32U',
      '#define FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET 1',
      '#define FLPROG_HTTP_SERVER_MAX_CLIENTS 2U',
      '#define FLPROG_HTTP_SERVER_MAX_HEADERS 8U',
      '#define FLPROG_WEB_SERVER_UNKNOWN 0U', '#define FLPROG_WEB_SERVER_GET 1U',
      '#define FLPROG_HTTP_SERVER_REGISTER_OK 0U', '#define FLPROG_HTTP_SERVER_REGISTER_CAPACITY 2U',
      '#define FLPROG_HTTP_SERVER_REGISTER_INVALID 1U', '#define FLPROG_HTTP_SERVER_REGISTER_MEMORY 4U',
      '#define FLPROG_HTTP_SERVER_REGISTER_WEBSOCKET_UNAVAILABLE 5U',
      'static const uint8_t WS_HANDLER_METHOD=254U;',
      'struct FLProgNetworkHttpServer;',
      'using FLProgNetworkHttpServerCallback=void(*)(FLProgNetworkHttpServer*);',
      'using FLProgNetworkWebSocketCallback=void(*)(FLProgNetworkHttpServer*,uint32_t,uint8_t,const uint8_t*,uint16_t);',
      'using FLProgNetworkHttpServerWebSocketRequestValidator=bool(*)(FLProgNetworkHttpServer*,const char*,const char*);',
      'void webSocketRouteMarker(FLProgNetworkHttpServer*){}',
      'class FLProgNetworkHttpServer { public:',
      'struct Handler { char uri[192]; uint8_t method; FLProgNetworkHttpServerCallback callback; };',
      'using RequestValidator=FLProgNetworkHttpServerWebSocketRequestValidator;',
      'Handler *_handlers=nullptr; uint8_t _handlerCapacity=0,_handlerCount=0,_registrationError=0,_clientCapacity=2; bool _running=false;',
      'FLProgNetworkHttpServerWebSocketRequestValidator _webSocketRequestValidator=nullptr; FLProgNetworkHttpServer *_legacyGroupMaster=nullptr; FLProgNetworkWebSocketCallback _webSocketCallback=nullptr;',
      'FLProgNetworkHttpServer()=default; ~FLProgNetworkHttpServer(){delete[] _handlers;}',
      'static bool equalsIgnoreCase(const char*,const char*); static void copyBounded(char*,size_t,const char*);',
      'static uint8_t getHttpMethodCode(const char *name){return name&&std::strcmp(name,"GET")==0?FLPROG_WEB_SERVER_GET:FLPROG_WEB_SERVER_UNKNOWN;}',
      'bool addHandler(const char*,FLProgNetworkHttpServerCallback,uint8_t); bool addHandler(const char*,FLProgNetworkHttpServerCallback,const char*); bool addWebSocketHandler(const char*,FLProgNetworkWebSocketCallback);',
      'uint8_t registrationError() const{return _registrationError;} uint8_t count()const{return _handlerCount;}',
      '};',
      extract('bool FLProgNetworkHttpServer::equalsIgnoreCase('),
      extract('void FLProgNetworkHttpServer::copyBounded('),
      extract('bool FLProgNetworkHttpServer::addHandler('),
      extract('bool FLProgNetworkHttpServer::addHandler(', source.indexOf('bool FLProgNetworkHttpServer::addHandler(') + 1),
      extract('bool FLProgNetworkHttpServer::addWebSocketHandler('),
      'static void noop(FLProgNetworkHttpServer*){}',
      'static void wsNoop(FLProgNetworkHttpServer*,uint32_t,uint8_t,const uint8_t*,uint16_t){}',
      'int main(){',
      'FLProgNetworkHttpServer full; char uri[64];',
      'for(unsigned i=0;i<32;i++){std::snprintf(uri,sizeof(uri),"/app/%02u",i);if(!full.addHandler(uri,noop,FLPROG_WEB_SERVER_GET))return 10;}',
      'if(full.count()!=32||!full.addHandler("/APP/00",noop,FLPROG_WEB_SERVER_GET)||full.count()!=32||full.registrationError()!=FLPROG_HTTP_SERVER_REGISTER_OK)return 11;',
      'if(!full.addHandler("APP/00",noop,FLPROG_WEB_SERVER_GET)||full.count()!=32||full.registrationError()!=FLPROG_HTTP_SERVER_REGISTER_OK)return 12;',
      'FLProgNetworkHttpServer services;',
      'for(unsigned i=0;i<30;i++){std::snprintf(uri,sizeof(uri),"/block/%02u",i);if(!services.addHandler(uri,noop,FLPROG_WEB_SERVER_GET))return 20;}',
      'if(!services.addHandler("/settings/save",noop,FLPROG_WEB_SERVER_GET)||!services.addHandler("/settings/read",noop,FLPROG_WEB_SERVER_GET)||services.count()!=32)return 21;',
      'if(services.addWebSocketHandler("/ws",wsNoop)||services.count()!=32||services.registrationError()!=FLPROG_HTTP_SERVER_REGISTER_CAPACITY)return 22;',
      'FLProgNetworkHttpServer missingRead;',
      'for(unsigned i=0;i<31;i++){std::snprintf(uri,sizeof(uri),"/block/%02u",i);if(!missingRead.addHandler(uri,noop,FLPROG_WEB_SERVER_GET))return 30;}',
      'if(!missingRead.addHandler("/settings/save",noop,FLPROG_WEB_SERVER_GET)||missingRead.addHandler("/settings/read",noop,FLPROG_WEB_SERVER_GET)||missingRead.count()!=32||missingRead.registrationError()!=FLPROG_HTTP_SERVER_REGISTER_CAPACITY)return 31;',
      'std::printf("route capacity passed: max=32 full=32 duplicate=idempotent service-exhaustion=reported\\n"); return 0;}',
    ].join('\n');
    fs.writeFileSync(cpp, src, 'utf8');
    const vsDevCmd = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat';
    const clExe = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';
    assert.ok(fs.existsSync(vsDevCmd) && fs.existsSync(clExe), 'MSVC BuildTools are required');
    fs.writeFileSync(batch, ['@echo off', `cd /d "${temp}"`, `call "${vsDevCmd}" >nul`, 'if errorlevel 1 exit /b 1', `"${clExe}" /nologo /EHsc /std:c++17 /utf-8 "${cpp}" /Fo:"${path.join(temp, 'routes.obj')}" /Fe:"${exe}"`, 'exit /b %errorlevel%', ''].join('\r\n'), 'utf8');
    const build = spawnSync('cmd.exe', ['/d', '/c', batch], { cwd: temp, encoding: 'utf8', windowsHide: true, timeout: 25000 });
    assert.equal(build.status, 0, `${build.stdout}\n${build.stderr}`);
    const result = spawnSync(exe, [], { cwd: temp, encoding: 'utf8', windowsHide: true, timeout: 3000 });
    assert.equal(result.status, 0, `${result.stdout}\n${result.stderr}`);
    assert.match(result.stdout, /route capacity passed: max=32 full=32 duplicate=idempotent service-exhaustion=reported/);
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
});
