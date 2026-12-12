'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const sourcePath = path.join(__dirname, '..', 'src', 'service', 'flprogNetworkHttpServer.cpp');
const compilerSetup = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat';
const compilerPath = 'C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Tools\\MSVC\\14.51.36231\\bin\\Hostx64\\x64\\cl.exe';

function extractProcessMethod(source) {
  const marker = 'void FLProgNetworkHttpServer::processWebSocket(';
  const start = source.indexOf(marker);
  assert.notEqual(start, -1, 'processWebSocket definition found');
  const open = source.indexOf('{', start);
  let depth = 0;
  for (let i = open; i < source.length; i++) {
    if (source[i] === '{') depth++;
    else if (source[i] === '}' && --depth === 0) return source.slice(start, i + 1);
  }
  throw new Error('processWebSocket braces are unbalanced');
}

function compileAndRun(baseline) {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'flprog-ws-partial-'));
  const cppPath = path.join(temp, 'partial_frame.cpp');
  const exePath = path.join(temp, 'partial_frame.exe');
  try {
  const method = extractProcessMethod(fs.readFileSync(sourcePath, 'utf8'));
  const harness = String.raw`
#include <cstdint>
#include <cstdio>
#include <vector>

static uint32_t fakeMillis = 0;
static uint32_t millis() { return fakeMillis; }
static const uint8_t FLPROG_HTTP_SERVER_STATE_WEBSOCKET = 4;
static const uint8_t FLPROG_HTTP_SERVER_STATE_CLOSING = 5;
static const uint8_t FLPROG_HTTP_SERVER_ERROR_TIMEOUT = 12;
static const uint16_t FLPROG_HTTP_SERVER_EVENT_TIMEOUT = 0x0010;
static const uint8_t WS_STATE_CONNECTED = 1;
static const uint8_t WS_STATE_CLOSING = 2;

class FLProgNetworkTcpServerClient {
public:
    std::vector<uint8_t> input;
    size_t readAt = 0;
    bool stopped = false;
    uint32_t writes = 0;
    int available() const { return (int)(input.size() - readAt); }
    int read() { return available() ? input[readAt++] : -1; }
    size_t write(const uint8_t *, size_t n) { ++writes; return n < writeLimit ? n : writeLimit; }
    size_t writeLimit = 1024;
    void stop() { stopped = true; }
};

class FLProgNetworkHttpServer {
public:
    struct ClientContext {
        uint8_t state = FLPROG_HTTP_SERVER_STATE_WEBSOCKET;
        uint8_t error = 0;
        uint32_t startedAt = 0;
        uint32_t lastActivityAt = 0;
        struct { uint8_t phase = WS_STATE_CONNECTED; uint8_t headerStep = 1; uint8_t closeAfterWrite = 0; uint32_t sessionId = 7; } websocket;
        uint16_t responseOffset = 0;
        uint16_t responseLength = 0;
        uint8_t response[128] = {};
    };
    uint32_t _requestTimeoutMs = 100;
    uint16_t _readBudget = 8;
    uint16_t _writeBudget = 8;
    uint32_t _timeoutCount = 0;
    uint16_t _events = 0;
    uint8_t _error = 0;
    uint32_t disconnects = 0;
    void notifyWebSocketDisconnect(uint8_t, ClientContext &) { ++disconnects; }
    bool consumeWebSocketByte(uint8_t, FLProgNetworkTcpServerClient &, ClientContext &, uint8_t) { return true; }
    void processWebSocket(uint8_t clientId, FLProgNetworkTcpServerClient &client, ClientContext &ctx);
};

` + method + String.raw`

static bool timedOut(const FLProgNetworkHttpServer &s, const FLProgNetworkHttpServer::ClientContext &c) {
    return c.state == FLPROG_HTTP_SERVER_STATE_CLOSING && c.error == FLPROG_HTTP_SERVER_ERROR_TIMEOUT && s._timeoutCount == 1 && s.disconnects == 1;
}

int main() {
    const bool baseline = ` + (baseline ? 'true' : 'false') + String.raw`;
    FLProgNetworkHttpServer s;
    FLProgNetworkHttpServer::ClientContext c;
    FLProgNetworkTcpServerClient client;

    c.startedAt = 1000; c.lastActivityAt = 1000; fakeMillis = 1100;
    s.processWebSocket(0, client, c);
    if (baseline) {
        if (c.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET || s._timeoutCount != 0 || s.disconnects != 0) return 11;
        std::printf("baseline reproduced: partial header remained connected; timeoutCount=%lu disconnects=%lu\\n", (unsigned long)s._timeoutCount, (unsigned long)s.disconnects);
        return 0;
    } else if (!timedOut(s, c) || !client.stopped || s._events != FLPROG_HTTP_SERVER_EVENT_TIMEOUT || c.responseLength != 0) return 12;

    // Unsigned elapsed time must work across millis() wrap.
    s = FLProgNetworkHttpServer(); c = FLProgNetworkHttpServer::ClientContext(); client = FLProgNetworkTcpServerClient();
    s._requestTimeoutMs = 50; c.startedAt = 0xfffffff0U; fakeMillis = 0x10U; client.input.push_back(1);
    s.processWebSocket(0, client, c);
    if (c.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET || c.startedAt != 0x10U) return 13;
    fakeMillis = 0x40U; s.processWebSocket(0, client, c);
    if (c.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET) return 14;
    fakeMillis = 0x50U; s.processWebSocket(0, client, c);
    if (!timedOut(s, c)) return 15;

    // Buffered bytes are processed instead of expiring before the read.
    s = FLProgNetworkHttpServer(); c = FLProgNetworkHttpServer::ClientContext(); client = FLProgNetworkTcpServerClient();
    c.startedAt = 100; fakeMillis = 300; client.input.push_back(1);
    s.processWebSocket(0, client, c);
    if (c.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET || c.startedAt != 300) return 16;

    // No timeout for normal idle, disabled timeout, or time spent writing output.
    s = FLProgNetworkHttpServer(); c = FLProgNetworkHttpServer::ClientContext(); client = FLProgNetworkTcpServerClient();
    c.websocket.headerStep = 0; c.startedAt = 1; fakeMillis = 500; s.processWebSocket(0, client, c);
    if (c.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET) return 17;
    s = FLProgNetworkHttpServer(); c = FLProgNetworkHttpServer::ClientContext(); client = FLProgNetworkTcpServerClient();
    s._requestTimeoutMs = 0; c.startedAt = 1; fakeMillis = 500; s.processWebSocket(0, client, c);
    if (c.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET) return 18;
    s = FLProgNetworkHttpServer(); c = FLProgNetworkHttpServer::ClientContext(); client = FLProgNetworkTcpServerClient();
    c.startedAt = 100; c.lastActivityAt = 150; c.responseLength = 20; client.writeLimit = 1; s._writeBudget = 1;
    fakeMillis = 150; s.processWebSocket(0, client, c);
    if (c.startedAt != 100 || c.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET) return 19;
    fakeMillis = 190; s.processWebSocket(0, client, c);
    fakeMillis = 199; s.processWebSocket(0, client, c);
    fakeMillis = 201; s.processWebSocket(0, client, c);
    if (!timedOut(s, c)) return 20;

    if (!baseline) std::printf("fixed behavior passed: timeout, wrap, progress, buffered input, idle, disabled, continuous TX, single disconnect\\n");
    return 0;
}
`;
  fs.writeFileSync(cppPath, harness, 'utf8');
  const batchPath = path.join(temp, 'compile-and-run.cmd');
  fs.writeFileSync(batchPath, [
    '@echo off',
    `call "${compilerSetup}" >nul`,
    'if errorlevel 1 exit /b 1',
    `"${compilerPath}" /nologo /EHsc /std:c++14 /W4 /Fo:"${path.join(temp, 'partial_frame.obj')}" /Fe:"${exePath}" partial_frame.cpp`,
    'if errorlevel 1 exit /b 1',
    'partial_frame.exe',
    'exit /b %errorlevel%', ''
  ].join('\r\n'), 'utf8');
  const result = spawnSync('cmd.exe', ['/d', '/c', batchPath], { encoding: 'utf8', cwd: temp, timeout: 30000, windowsHide: true });
  return { status: result.status, stdout: result.stdout, stderr: result.stderr };
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

const baseline = process.env.NET29_EXPECT_BASELINE === '1';
if (!fs.existsSync(compilerSetup) || !fs.existsSync(compilerPath)) {
  test('partial frame timeout harness requires MSVC', { skip: 'MSVC vcvars64.bat is unavailable' }, () => {});
} else test(baseline ? 'baseline reproduces stalled partial frame' : 'partial frame timeout and surrounding semantics', () => {
  const result = compileAndRun(baseline);
  assert.equal(result.status, 0, `harness failed (${result.status}):\n${result.stdout}\n${result.stderr}`);
  assert.match(result.stdout, baseline ? /baseline reproduced/ : /fixed behavior passed/);
});
