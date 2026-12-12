"""Compile selected real method bodies against tiny host fakes and fake millis()."""
from __future__ import annotations

import os
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
QA = ROOT.parent / "qa-net" / "net27-runtime"


def extract_method(source: str, qualified_name: str) -> str:
    marker = source.index(qualified_name)
    start = source.rfind("\n", 0, marker) + 1
    brace = source.index("{", marker)
    depth = 0
    i = brace
    state = "code"
    while i < len(source):
        ch = source[i]
        nxt = source[i + 1] if i + 1 < len(source) else ""
        if state == "code":
            if ch == '"': state = "string"
            elif ch == "'": state = "char"
            elif ch == "/" and nxt == "/": state = "line_comment"; i += 1
            elif ch == "/" and nxt == "*": state = "block_comment"; i += 1
            elif ch == "{": depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return source[start:i + 1]
        elif state == "string":
            if ch == "\\": i += 1
            elif ch == '"': state = "code"
        elif state == "char":
            if ch == "\\": i += 1
            elif ch == "'": state = "code"
        elif state == "line_comment":
            if ch in "\r\n": state = "code"
        elif state == "block_comment" and ch == "*" and nxt == "/":
            state = "code"; i += 1
        i += 1
    raise ValueError(f"Unbalanced method body: {qualified_name}")


def extract_ota_parts(source: str) -> tuple[str, str]:
    enum = re.search(r"enum\s*:\s*uint8_t\s*\{[\s\S]*?\};", source)
    timeouts = re.findall(r"static const uint32_t WIZNET_OTA_\w+_TIMEOUT_MS\s*=\s*\d+UL;", source)
    if not enum or len(timeouts) != 3:
        raise ValueError("OTA states or timeout constants were not found")
    return enum.group(0), "\n".join(timeouts)


def build_source() -> str:
    ota_src = (ROOT / "src/service/flprogNetworkOtaWiznet.cpp").read_text(encoding="utf-8")
    tcp_src = (ROOT / "src/tcp/flprogEthernetServer.cpp").read_text(encoding="utf-8")
    ota_enum, ota_timeouts = extract_ota_parts(ota_src)
    ota_methods = "\n\n".join(extract_method(ota_src, f"FLProgNetworkOtaWiznet::{name}(") for name in
        ("pool", "streamFirmware", "abortUpdate", "fail"))
    tcp_methods = "\n\n".join(extract_method(tcp_src, f"FLProgEthernetServer::{name}(") for name in
        ("currentClient", "noteNativeError", "connected"))

    return r'''#define _CRT_SECURE_NO_WARNINGS
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstddef>

static uint32_t fakeNow = 0;
static uint32_t millis() { return fakeNow; }

#define FLPROG_NETWORK_COMPILE_WIZNET_OTA 1
#define FLPROG_SOCKET_RESULT_WAIT 1
#define FLPROG_SOCKET_RESULT_ERROR 2
#define FLPROG_TCP_CLIENT_ERROR_NONE 0
#define FLPROG_SOCKET_STATE_ERROR 9
#define FLPROG_TCP_SERVER_ERROR_NONE 0
#define FLPROG_NOT_REDY_STATUS 0
#define FLPROG_READY_STATUS 1
#define FLPROG_NOT_ERROR 0
#define FLPROG_ETHERNET_SERVER_SOKET_ERROR 7
#define FLPROG_ETHERNET_HARDWARE_INIT_ERROR 8
#define FLPROG_ETHERNET_INTERFACE_NOT_READY_ERROR 9

static const int U_FLASH = 0;

struct FakeEsp { int restarts = 0; void restart() { ++restarts; } };
static FakeEsp ESP;

struct FakeUpdate {
    bool running = false;
    int aborts = 0;
    bool begin(uint32_t, int) { running = true; return true; }
    bool setMD5(const char *) { return true; }
    size_t write(const uint8_t *, size_t n) { return n; }
    bool end(bool) { running = false; return true; }
    void abort() { ++aborts; running = false; }
};
static FakeUpdate Update;

struct FLProgNetworkInterface {
    bool ready = true;
    bool wiznetIsReady() const { return ready; }
};
struct FLProgNetworkUdp {
    int parsePacket() { return 0; }
    int read(uint8_t *, size_t) { return 0; }
    int remoteIP() const { return 0; }
    uint16_t remotePort() const { return 0; }
    bool beginPacket(int, uint16_t) { return true; }
    size_t write(const uint8_t *, size_t n) { return n; }
    bool endPacket() { return true; }
};
struct FLProgNetworkTcpClient {
    uint8_t result = FLPROG_SOCKET_RESULT_WAIT;
    uint8_t error = FLPROG_TCP_CLIENT_ERROR_NONE;
    uint8_t socketState = 0;
    bool isConnected = false;
    int avail = 0;
    int reads = 0;
    uint8_t connect(int, uint16_t) { return result; }
    uint8_t clientError() const { return error; }
    uint8_t state() const { return socketState; }
    bool connected() const { return isConnected; }
    int available() const { return avail; }
    int read(uint8_t *, size_t) { ++reads; return 0; }
    size_t write(const uint8_t *, size_t n) { return n; }
    void stop() { isConnected = false; }
};

''' + ota_enum + "\n" + ota_timeouts + r'''

class FLProgNetworkOtaWiznet {
public:
    FLProgNetworkInterface networkObject;
    FLProgNetworkUdp * _udp = nullptr;
    FLProgNetworkTcpClient *_client = nullptr;
    int _host = 0;
    uint16_t _hostPort = 0;
    uint32_t _imageSize = 0;
    uint32_t _bytesReceived = 0;
    uint32_t _updateStartCount = 0;
    uint32_t _updateEndCount = 0;
    uint32_t _updateErrorCount = 0;
    uint32_t _restartAt = 0;
    uint32_t _stateStartedAt = 0;
    uint32_t _lastProgressAt = 0;
    char _expectedMd5[33] = {0};
    uint8_t _state = WIZNET_OTA_IDLE;
    uint8_t _error = 0;
    bool _ready = true;
    bool _updating = false;
    bool _ownsUpdate = false;
    bool _connectRequested = false;
    FLProgNetworkInterface *serviceNetwork() { return &networkObject; }
    bool receiveInvitation() { return false; }
    bool verifyAuth(const char *, const char *) { return false; }
    void pool();
    void streamFirmware();
    void abortUpdate();
    void fail(uint8_t);
};

''' + ota_methods + r'''

struct FakeSource { bool ready = true; bool isReady() const { return ready; } };
struct FLProgNetworkTcpServerClient {
    bool active = false;
    bool connected() const { return active; }
};
struct FakeNativeServer {
    uint8_t error = FLPROG_TCP_SERVER_ERROR_NONE;
    bool listener = false;
    FLProgNetworkTcpServerClient *accepted = nullptr;
    uint8_t serverError() const { return error; }
    FLProgNetworkTcpServerClient *client(uint8_t) { return accepted; }
    bool listening() const { return listener; }
};
class FLProgEthernetServer {
public:
    FakeSource source;
    FakeSource *_sourse = &source;
    FakeNativeServer _server;
    bool _isInit = true;
    uint8_t _status = FLPROG_NOT_REDY_STATUS;
    uint8_t _errorCode = FLPROG_NOT_ERROR;
    int flagUpdates = 0;
    void begin() { _isInit = true; }
    void noteNativeError();
    FLProgNetworkTcpServerClient *currentClient();
    void setFlags() { ++flagUpdates; }
    uint8_t connected();
};

''' + tcp_methods + r'''

int main() {
    FLProgNetworkTcpClient client;
    FLProgNetworkOtaWiznet ota;
    ota._client = &client;

    // connect() returned WAIT, but the later socket transition reports ERROR.
    Update.running = true;
    ota._ownsUpdate = true;
    ota._state = WIZNET_OTA_WAIT_CLIENT;
    client.socketState = FLPROG_SOCKET_STATE_ERROR;
    fakeNow = 100;
    ota.pool();
    assert(Update.aborts == 1 && !Update.running);
    assert(ota._state == WIZNET_OTA_IDLE && ota._error == 6);

    // A connect that stays pending is bounded by the timeout.
    Update.running = true;
    ota._ownsUpdate = true;
    ota._state = WIZNET_OTA_WAIT_CLIENT;
    ota._stateStartedAt = 0;
    client.socketState = 0;
    fakeNow = WIZNET_OTA_CONNECT_TIMEOUT_MS;
    ota.pool();
    assert(Update.aborts == 2 && !Update.running);

    // abortUpdate() must leave an unrelated global Update operation alone.
    Update.running = true;
    ota._ownsUpdate = false;
    ota.abortUpdate();
    assert(Update.aborts == 2 && Update.running);

    // Link loss discards WAIT_AUTH without aborting a foreign Update.
    ota._ready = true;
    ota.networkObject.ready = false;
    ota._state = WIZNET_OTA_WAIT_AUTH;
    ota._ownsUpdate = false;
    ota.pool();
    assert(ota._state == WIZNET_OTA_IDLE && Update.aborts == 2 && Update.running);

    // A completed OTA restart transition is serviced even when link is down.
    ota._state = WIZNET_OTA_RESTART;
    ota._restartAt = fakeNow;
    ota.pool();
    assert(ESP.restarts == 1);

    // Receive timeout is checked before a stuck/non-progressing read.
    ota.networkObject.ready = true;
    ota._state = WIZNET_OTA_RECEIVE;
    ota._ownsUpdate = true;
    ota._lastProgressAt = 0;
    client.avail = 8;
    fakeNow += WIZNET_OTA_PROGRESS_TIMEOUT_MS;
    ota.pool();
    assert(client.reads == 0 && Update.aborts == 3);

    // An accepted single Wiznet client may consume the slot that otherwise listens.
    FLProgEthernetServer server;
    FLProgNetworkTcpServerClient accepted;
    accepted.active = true;
    server._server.accepted = &accepted;
    server._server.listener = false;
    assert(server.connected() == 1);
    assert(server._status == FLPROG_READY_STATUS);

    // Without a client, report NOT_READY while listen is down, then recover READY.
    server._server.accepted = nullptr;
    assert(server.connected() == 0);
    assert(server._status == FLPROG_NOT_REDY_STATUS);
    assert(server._errorCode == FLPROG_NOT_ERROR);
    server._server.listener = true;
    server._server.error = FLPROG_TCP_SERVER_ERROR_NONE;
    assert(server.connected() == 0);
    assert(server._status == FLPROG_READY_STATUS && server._errorCode == FLPROG_NOT_ERROR);

    // A latched native failure is visible and cleared when the listener recovers.
    server._server.error = 1;
    assert(server.connected() == 0);
    assert(server._status == FLPROG_NOT_REDY_STATUS);
    assert(server._errorCode == FLPROG_ETHERNET_SERVER_SOKET_ERROR);
    server._server.error = FLPROG_TCP_SERVER_ERROR_NONE;
    assert(server.connected() == 0);
    assert(server._status == FLPROG_READY_STATUS && server._errorCode == FLPROG_NOT_ERROR);
}
'''


def main() -> int:
    QA.mkdir(parents=True, exist_ok=True)
    generated = QA / "net27_runtime_behavior.cpp"
    generated.write_text(build_source(), encoding="utf-8")
    vcvars = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat")
    if not vcvars.exists():
        raise FileNotFoundError(vcvars)
    exe = QA / "net27_runtime_behavior.exe"
    batch = QA / "build_net27_runtime_behavior.cmd"
    batch.write_text(
        "@echo off\n"
        f'call "{vcvars}"\n'
        f'cd /d "{QA}"\n'
        f'cl /nologo /W4 /EHsc "{generated}" /Fe:"{exe}"\n'
        "if errorlevel 1 exit /b %errorlevel%\n"
        f'"{exe}"\n',
        encoding="ascii",
    )
    result = subprocess.run([os.environ.get("COMSPEC", "cmd.exe"), "/d", "/c", str(batch)], check=False)
    if result.returncode == 0:
        print("NET27_RUNTIME_BEHAVIOR_PASS")
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
