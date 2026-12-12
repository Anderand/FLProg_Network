#include "../flprogNetworkProfile.h"
#if !FLPROG_NETWORK_AVR_LITE
/*
 * FLProg_Network — flprogNetworkHttpServer.cpp
 * Назначение: HTTP server поверх native TCP server.
 *
 * Архитектурные заметки:
 * - Приём клиента и разбор запроса выполняются неблокирующе.
 * - Сетевой lifecycle наследуется от выбранного NetworkDevice/A3.
 * - Не добавлять сюда platform-specific socket операции.
 *
 * Комментарии описывают контракт и причины решений; рабочую логику файла не дублируют.
 * Расширенный контракт сопровождения:
 * - Transport описывает availability, identity и generation, а не прикладной TCP/HTTP policy.
 * - Реальная смена link/readiness меняет generation один раз и уведомляет socket layer без каскадных ложных reset.
 * - Stub остается inert: включение заголовка не регистрирует backend и не меняет поведение существующей сети.
 * Extended maintenance contract:
 * - Transport describes availability, identity and generation, not application TCP/HTTP policy.
 * - A real link/readiness change increments generation once and notifies the socket layer without cascaded false resets.
 * - A stub stays inert: including its header neither registers a backend nor changes existing network behavior.
 */
#include <new>
#include "flprogNetworkHttpServer.h"
#include "../flprogNetwork.h"
#include <stdio.h>
#include <string.h>

namespace
{
static const uint8_t WS_HANDLER_METHOD = 254U;
static const uint8_t WS_STATE_CONNECTED = 2U;
static const uint8_t WS_STATE_CLOSING = 3U;

void webSocketRouteMarker(FLProgNetworkHttpServer *) {}

bool wsTokenEquals(const char *begin, size_t length, const char *token)
{
    while (length && (*begin == ' ' || *begin == '\t')) { ++begin; --length; }
    while (length && (begin[length - 1] == ' ' || begin[length - 1] == '\t')) --length;
    const size_t tokenLength = strlen(token);
    if (length != tokenLength) return false;
    for (size_t i = 0; i < length; ++i)
    {
        char a = begin[i];
        char b = token[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

bool wsHasToken(const char *value, const char *token)
{
    if (value == nullptr) return false;
    const char *cursor = value;
    while (*cursor)
    {
        const char *end = strchr(cursor, ',');
        if (end == nullptr) end = cursor + strlen(cursor);
        if (wsTokenEquals(cursor, (size_t)(end - cursor), token)) return true;
        if (*end == 0) break;
        cursor = end + 1;
    }
    return false;
}

int wsBase64Value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool wsValidKey(const char *key)
{
    if (key == nullptr || strlen(key) != 24 || key[22] != '=' || key[23] != '=') return false;
    uint8_t decoded = 0;
    uint32_t bits = 0;
    uint8_t bitCount = 0;
    for (size_t i = 0; i < 22; ++i)
    {
        const int value = wsBase64Value(key[i]);
        if (value < 0) return false;
        bits = (bits << 6) | (uint32_t)value;
        bitCount = (uint8_t)(bitCount + 6);
        if (bitCount >= 8)
        {
            bitCount = (uint8_t)(bitCount - 8);
            ++decoded;
            bits &= bitCount == 0 ? 0U : ((1UL << bitCount) - 1UL);
        }
    }
    return decoded == 16 && bitCount == 4 && bits == 0;
}

void wsSha1(const uint8_t *data, size_t length, uint8_t digest[20])
{
    uint32_t h0 = 0x67452301UL, h1 = 0xEFCDAB89UL, h2 = 0x98BADCFEUL;
    uint32_t h3 = 0x10325476UL, h4 = 0xC3D2E1F0UL;
    uint8_t block[64];
    const size_t padded = ((length + 1U + 8U + 63U) / 64U) * 64U;
    const uint64_t bitLength = (uint64_t)length * 8U;
    for (size_t offset = 0; offset < padded; offset += 64)
    {
        memset(block, 0, sizeof(block));
        for (size_t i = 0; i < 64 && offset + i < length; ++i) block[i] = data[offset + i];
        if (offset <= length && length < offset + 64) block[length - offset] = 0x80;
        if (offset + 64 == padded)
            for (uint8_t i = 0; i < 8; ++i)
                block[56 + i] = (uint8_t)(bitLength >> (56U - 8U * i));
        uint32_t w[16];
        for (uint8_t i = 0; i < 16; ++i)
        {
            const uint8_t p = (uint8_t)(i * 4U);
            w[i] = ((uint32_t)block[p] << 24) | ((uint32_t)block[p + 1] << 16) |
                   ((uint32_t)block[p + 2] << 8) | (uint32_t)block[p + 3];
        }
        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (uint8_t i = 0; i < 80; ++i)
        {
            uint32_t word;
            if (i < 16)
            {
                word = w[i];
            }
            else
            {
                const uint8_t index = i & 15U;
                const uint32_t x = w[(i - 3U) & 15U] ^ w[(i - 8U) & 15U] ^
                                   w[(i - 14U) & 15U] ^ w[index];
                word = (x << 1) | (x >> 31);
                w[index] = word;
            }
            uint32_t f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999UL; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1UL; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCUL; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6UL; }
            const uint32_t temp = ((a << 5) | (a >> 27)) + f + e + k + word;
            e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = temp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }
    const uint32_t words[5] = {h0, h1, h2, h3, h4};
    for (uint8_t i = 0; i < 5; ++i)
        for (uint8_t j = 0; j < 4; ++j)
            digest[i * 4U + j] = (uint8_t)(words[i] >> (24U - 8U * j));
}

void wsBase64Encode20(const uint8_t input[20], char output[29])
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t out = 0;
    for (size_t i = 0; i < 20; i += 3)
    {
        const uint32_t a = input[i];
        const uint32_t b = i + 1 < 20 ? input[i + 1] : 0;
        const uint32_t c = i + 2 < 20 ? input[i + 2] : 0;
        const uint32_t value = (a << 16) | (b << 8) | c;
        output[out++] = alphabet[(value >> 18) & 63U];
        output[out++] = alphabet[(value >> 12) & 63U];
        output[out++] = i + 1 < 20 ? alphabet[(value >> 6) & 63U] : '=';
        output[out++] = i + 2 < 20 ? alphabet[value & 63U] : '=';
    }
    output[out] = 0;
}

bool wsValidUtf8(const uint8_t *data, uint16_t length)
{
    uint16_t i = 0;
    while (i < length)
    {
        const uint8_t c = data[i++];
        if (c < 0x80) continue;
        uint8_t need;
        uint32_t code;
        if (c >= 0xC2 && c <= 0xDF) { need = 1; code = c & 0x1FU; }
        else if (c >= 0xE0 && c <= 0xEF) { need = 2; code = c & 0x0FU; }
        else if (c >= 0xF0 && c <= 0xF4) { need = 3; code = c & 0x07U; }
        else return false;
        if ((uint16_t)(length - i) < need) return false;
        for (uint8_t n = 0; n < need; ++n)
        {
            const uint8_t x = data[i++];
            if ((x & 0xC0U) != 0x80U) return false;
            code = (code << 6) | (x & 0x3FU);
        }
        if ((need == 1 && code < 0x80) || (need == 2 && code < 0x800) ||
            (need == 3 && code < 0x10000) || code > 0x10FFFF ||
            (code >= 0xD800 && code <= 0xDFFF)) return false;
    }
    return true;
}

bool wsValidCloseCode(uint16_t code)
{
    if (code < 1000 || code >= 5000 || code == 1004 || code == 1005 ||
        code == 1006 || code == 1015) return false;
    return code < 1016 || code >= 3000;
}
}

FLProgNetworkHttpServer *FLProgNetworkHttpServer::_legacyGroupMasters[4] = {nullptr, nullptr, nullptr, nullptr};

FLProgNetworkHttpServer::FLProgNetworkHttpServer()
    : _handlers(nullptr),
      _handlerCapacity(0),
      _registrationError(FLPROG_HTTP_SERVER_REGISTER_OK),
      _handlerCount(0),
      _notFoundCallback(nullptr),
      _webSocketCallback(nullptr),
      _webSocketRequestValidator(nullptr),
      _nextWebSocketSession(0),
      _running(false),
      _route(0),
      _port(80),
      _maxClients(FLPROG_HTTP_SERVER_MAX_CLIENTS),
      _currentSlot(-1),
      _error(FLPROG_HTTP_SERVER_ERROR_NONE),
      _events(FLPROG_HTTP_SERVER_EVENT_NONE),
      _requestTimeoutMs(FLPROG_HTTP_SERVER_REQUEST_TIMEOUT_MS),
      _readBudget(FLPROG_HTTP_SERVER_READ_BUDGET),
      _writeBudget(FLPROG_HTTP_SERVER_WRITE_BUDGET),
      _skippingEvents(0),
      _skipCounter(0),
      _requestCount(0),
      _responseCount(0),
      _notFoundCount(0),
      _badRequestCount(0),
      _timeoutCount(0),
      _rejectedBodyCount(0),
      _responseOverflowCount(0),
      _legacyNetwork(nullptr),
      _legacyAutoStart(false),
      _browserHeaderCompatibility(false),
      _webSocketCallbackDepth(0),
      _clearHandlersPending(false),
      _clearingHandlers(false),
      _deferredEndPending(false),
      _ending(false),
      _legacyGroupMaster(nullptr),
      _legacyGroupAttached(false),
      _legacyGroupEpoch(0),
      _legacySecondaryTcpServer(nullptr),
      _legacySecondaryRoute(FLPROG_NETWORK_ROUTE_DEFAULT),
      _sharedListenerCount(0),
      _legacySharedContextOwner(0),
      _legacyProcessingClient(nullptr),
      _legacyDirectClient(nullptr),
      _legacyDirectResponse(false),
      _legacyDirectFailed(false),
      _legacyDirectBytes(0)
{
    for (uint8_t i = 0; i < FLPROG_HTTP_SERVER_MAX_SHARED_LISTENERS; ++i)
    {
        _sharedListeners[i] = nullptr;
    }
}

// WS02 compatibility constructor expected by FLProg 9.x generated projects.
// Historical behavior is preserved: do not start networking during global
// static construction; remember source+port and start later from pool().
FLProgNetworkHttpServer::FLProgNetworkHttpServer(
    FLProgNetworkInterface *legacyNetwork,
    uint16_t portValue)
    : FLProgNetworkHttpServer()
{
    _legacyNetwork = legacyNetwork;
    _port = portValue == 0 ? 80 : portValue;
    _maxClients = 1;
    _legacyAutoStart = legacyNetwork != nullptr;

#if FLPROG_HTTP_SERVER_LEGACY_AUTOSHARE_SAME_PORT
    if (_legacyAutoStart)
    {
        for (uint8_t i = 0; i < 4; ++i)
        {
            if (_legacyGroupMasters[i] != nullptr && _legacyGroupMasters[i]->_port == _port)
            {
                _legacyGroupMaster = _legacyGroupMasters[i];
                return;
            }
        }
        for (uint8_t i = 0; i < 4; ++i)
        {
            if (_legacyGroupMasters[i] == nullptr)
            {
                _legacyGroupMasters[i] = this;
                break;
            }
        }
    }
#endif
}

FLProgNetworkHttpServer::~FLProgNetworkHttpServer()
{
    for (uint8_t i = 0; i < 4; ++i)
    {
        if (_legacyGroupMasters[i] == this) _legacyGroupMasters[i] = nullptr;
    }
    end();
    delete[] _clients;
    _clients = nullptr;
    _clientCapacity = 0;
    delete[] _handlers;
    _handlers = nullptr;
    _handlerCapacity = 0;
}

void FLProgNetworkHttpServer::poolLegacyGroupFollower()
{
    if (_legacyGroupMaster == nullptr || _legacyNetwork == nullptr) return;

    if (_legacyGroupEpoch != _legacyGroupMaster->_legacyGroupEpoch)
    {
        _legacyGroupAttached = 0;
        _legacyGroupEpoch = _legacyGroupMaster->_legacyGroupEpoch;
    }

    // The first constructed object may be unavailable while a later W5500
    // interface is already ready. Let that follower provide the initial
    // listener; handlers and route ownership still live on the master.
    if (!_legacyGroupMaster->_running)
    {
        uint8_t route = FLPROG_NETWORK_ROUTE_DEFAULT;
        bool ready = false;
        const uint8_t mode = _legacyNetwork->networkMode();
        if (mode == FLPROG_NETWORK_MODE_WIFI)
        {
            ready = _legacyNetwork->wifiIsReady() || _legacyNetwork->accessPointIsReady();
            route = _legacyNetwork->wifiIsReady()
                ? FLPROG_NETWORK_ROUTE_WIFI : FLPROG_NETWORK_ROUTE_WIFI_AP;
        }
        else if (mode == FLPROG_NETWORK_MODE_ETHERNET)
        {
            ready = _legacyNetwork->isReady();
            route = FLPROG_NETWORK_ROUTE_ETHERNET;
        }
        if (ready && _legacyGroupMaster->begin(*_legacyNetwork, _legacyGroupMaster->_port, route, 1))
        {
            _legacyGroupEpoch = _legacyGroupMaster->_legacyGroupEpoch;
            _legacyGroupAttached |= mode == FLPROG_NETWORK_MODE_WIFI
                ? (route == FLPROG_NETWORK_ROUTE_WIFI ? 0x01 : 0x02) : 0x01;
        }
    }

    // The primary object starts on its own interface. Followers only add an
    // interface once it is actually ready, so an absent Wi-Fi module never
    // blocks working W5500 listeners.
    if (!_legacyGroupMaster->_running) return;

    // If the follower supplied the first ready interface, attach the original
    // master's interface later when it becomes ready. Track these bits on the
    // master so the same W5500/STA/AP listener is never added twice.
    FLProgNetworkInterface *original = _legacyGroupMaster->_legacyNetwork;
    if (original != nullptr && _legacyGroupMaster->serviceNetwork() != original)
    {
        const uint8_t originalMode = original->networkMode();
        if (originalMode == FLPROG_NETWORK_MODE_WIFI)
        {
            if (!(_legacyGroupMaster->_legacyGroupAttached & 0x01) && original->wifiIsReady() &&
                _legacyGroupMaster->addSharedListener(*original, FLPROG_NETWORK_ROUTE_WIFI))
                _legacyGroupMaster->_legacyGroupAttached |= 0x01;
            if (!(_legacyGroupMaster->_legacyGroupAttached & 0x02) && original->accessPointIsReady() &&
                _legacyGroupMaster->addSharedListener(*original, FLPROG_NETWORK_ROUTE_WIFI_AP))
                _legacyGroupMaster->_legacyGroupAttached |= 0x02;
        }
        else if (originalMode == FLPROG_NETWORK_MODE_ETHERNET && original->isReady() &&
                 !(_legacyGroupMaster->_legacyGroupAttached & 0x01) &&
                 _legacyGroupMaster->addSharedListener(*original, FLPROG_NETWORK_ROUTE_ETHERNET))
            _legacyGroupMaster->_legacyGroupAttached |= 0x01;
    }

    const uint8_t mode = _legacyNetwork->networkMode();
    if (mode == FLPROG_NETWORK_MODE_WIFI)
    {
        if (!(_legacyGroupAttached & 0x01) && _legacyNetwork->wifiIsReady() &&
            _legacyGroupMaster->addSharedListener(*_legacyNetwork, FLPROG_NETWORK_ROUTE_WIFI))
        {
            _legacyGroupAttached |= 0x01;
        }
        if (!(_legacyGroupAttached & 0x02) && _legacyNetwork->accessPointIsReady() &&
            _legacyGroupMaster->addSharedListener(*_legacyNetwork, FLPROG_NETWORK_ROUTE_WIFI_AP))
        {
            _legacyGroupAttached |= 0x02;
        }
        return;
    }

    if (!(_legacyGroupAttached & 0x01) && _legacyNetwork->isReady() &&
        _legacyGroupMaster->addSharedListener(*_legacyNetwork, FLPROG_NETWORK_ROUTE_ETHERNET))
    {
        _legacyGroupAttached |= 0x01;
    }
}

bool FLProgNetworkHttpServer::ensureContextCapacity(uint8_t required)
{
    if (required == 0 || required > FLPROG_HTTP_SERVER_MAX_CLIENTS) return false;
    if (_clients != nullptr && _clientCapacity == required) return true;

    ClientContext *replacement = new (std::nothrow) ClientContext[required];
    if (replacement == nullptr) return false;

    for (uint8_t i = 0; i < required; ++i)
    {
        resetContext(replacement[i], false);
    }

    delete[] _clients;
    _clients = replacement;
    _clientCapacity = required;
    return true;
}

bool FLProgNetworkHttpServer::equalsIgnoreCase(const char *left, const char *right)
{
    if (left == nullptr || right == nullptr) return left == right;
    while (*left != 0 && *right != 0)
    {
        char a = *left++;
        char b = *right++;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return *left == 0 && *right == 0;
}

void FLProgNetworkHttpServer::copyBounded(char *destination, size_t capacity, const char *source)
{
    if (destination == nullptr || capacity == 0) return;
    if (source == nullptr) source = "";
    size_t length = strlen(source);
    if (length >= capacity) length = capacity - 1;
    if (length != 0) memcpy(destination, source, length);
    destination[length] = 0;
}

int FLProgNetworkHttpServer::hexValue(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

bool FLProgNetworkHttpServer::parseUnsigned(const char *value, uint32_t &result)
{
    if (value == nullptr || *value == 0) return false;
    uint32_t parsed = 0;
    bool any = false;
    while (*value == ' ' || *value == '\t') ++value;
    while (*value >= '0' && *value <= '9')
    {
        const uint8_t digit = (uint8_t)(*value - '0');
        if (parsed > (0xFFFFFFFFUL - digit) / 10UL) return false;
        parsed = parsed * 10UL + digit;
        any = true;
        ++value;
    }
    while (*value == ' ' || *value == '\t') ++value;
    if (!any || *value != 0) return false;
    result = parsed;
    return true;
}

const char *FLProgNetworkHttpServer::reasonPhrase(int statusCode)
{
    switch (statusCode)
    {
        case 200: return "OK";
        case 201: return "Created";
        case 202: return "Accepted";
        case 204: return "No Content";
        case 301: return "Moved Permanently";
        case 302: return "Found";
        case 303: return "See Other";
        case 307: return "Temporary Redirect";
        case 308: return "Permanent Redirect";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 411: return "Length Required";
        case 413: return "Payload Too Large";
        case 414: return "URI Too Long";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 503: return "Service Unavailable";
        default: return "OK";
    }
}

bool FLProgNetworkHttpServer::begin(
    FLProgNetworkInterface &network,
    uint16_t portValue,
    uint8_t routeValue,
    uint8_t maxClientsValue)
{
    end();
    if (portValue == 0 || maxClientsValue == 0 || maxClientsValue > FLPROG_HTTP_SERVER_MAX_CLIENTS)
    {
        _error = FLPROG_HTTP_SERVER_ERROR_CONFIG;
        return false;
    }

    _route = routeValue;
    _port = portValue;
    const uint8_t requiredClients = (_webSocketCallback != nullptr && maxClientsValue == 1)
        ? 2 : maxClientsValue;
    if (requiredClients > FLPROG_HTTP_SERVER_MAX_CLIENTS)
    {
        _error = FLPROG_HTTP_SERVER_ERROR_CONFIG;
        return false;
    }
    _maxClients = requiredClients;
    _events = FLPROG_HTTP_SERVER_EVENT_NONE;
    _error = FLPROG_HTTP_SERVER_ERROR_NONE;

    if (!ensureContextCapacity(requiredClients))
    {
        _error = FLPROG_HTTP_SERVER_ERROR_SERVICE_LIMIT;
        return false;
    }

    // Register the TCP server first so its accept/cleanup work runs before the
    // HTTP parser in the same FLProgNetworkInterface::pool() pass.
    if (!_tcpServer.begin(network, portValue, routeValue, requiredClients))
    {
        _error = FLPROG_HTTP_SERVER_ERROR_TCP_SERVER;
        return false;
    }
    if (!attach(network))
    {
        _tcpServer.end();
        _error = FLPROG_HTTP_SERVER_ERROR_SERVICE_LIMIT;
        return false;
    }

    for (uint8_t i = 0; i < _clientCapacity; ++i)
    {
        notifyWebSocketDisconnect(i, _clients[i]);
        resetContext(_clients[i], false);
    }
    _running = true;
    return true;
}

bool FLProgNetworkHttpServer::addSharedListener(
    FLProgNetworkInterface &network,
    uint8_t routeValue)
{
    // This is intentionally an opt-in low-level extension. Generated legacy
    // code continues to use its one source interface unchanged.
    if (!_running ||
        _sharedListenerCount >= FLPROG_HTTP_SERVER_MAX_SHARED_LISTENERS)
    {
        return false;
    }

    FLProgNetworkTcpServer *listener = new (std::nothrow) FLProgNetworkTcpServer();
    if (listener == nullptr)
    {
        return false;
    }

    if (!listener->beginChild(network, _port, routeValue, _maxClients))
    {
        delete listener;
        return false;
    }

    _sharedListeners[_sharedListenerCount++] = listener;
    return true;
}

uint8_t FLProgNetworkHttpServer::sharedListenerSocketStatus(uint8_t index) const
{
    if (index >= _sharedListenerCount || _sharedListeners[index] == nullptr)
    {
        return FLPROG_WIZNET_SOCK_CLOSED;
    }
    return _sharedListeners[index]->wiznetSocketStatus();
}

bool FLProgNetworkHttpServer::sharedListenerSendPending(uint8_t index) const
{
    return index < _sharedListenerCount && _sharedListeners[index] != nullptr &&
           _sharedListeners[index]->wiznetSendPending();
}

uint8_t FLProgNetworkHttpServer::sharedListenerLastWiznetCloseEvent(uint8_t index) const
{
    if (index >= _sharedListenerCount || _sharedListeners[index] == nullptr)
    {
        return FLPROG_TCP_BACKEND_EVENT_NONE;
    }
    return _sharedListeners[index]->lastWiznetCloseEvent();
}

void FLProgNetworkHttpServer::end()
{
    if (_webSocketCallbackDepth != 0 || _ending)
    {
        _deferredEndPending = true;
        return;
    }
    _ending = true;
    _deferredEndPending = false;
    ++_legacyGroupEpoch;
    if (_legacyGroupEpoch == 0) ++_legacyGroupEpoch;
    _running = false;
    _currentSlot = -1;
    _legacySharedContextOwner = 0;
    _legacyProcessingClient = nullptr;
    _legacyDirectClient = nullptr;
    _legacyDirectResponse = false;
    _legacyDirectFailed = false;
    // Notify while every listener pointer is still alive. Callbacks may call
    // clearHandlers(); teardown detaches owner pointers only after callbacks.
    for (uint8_t i = 0; i < _clientCapacity; ++i)
        notifyWebSocketDisconnect(i, _clients[i]);
    detach();
    _tcpServer.end();
    if (_legacySecondaryTcpServer != nullptr)
    {
        _legacySecondaryTcpServer->end();
        delete _legacySecondaryTcpServer;
        _legacySecondaryTcpServer = nullptr;
    }
    for (uint8_t i = 0; i < _sharedListenerCount; ++i)
    {
        if (_sharedListeners[i] != nullptr)
        {
            _sharedListeners[i]->end();
            delete _sharedListeners[i];
            _sharedListeners[i] = nullptr;
        }
    }
    _sharedListenerCount = 0;
    _legacyGroupAttached = 0;
    _legacySecondaryRoute = FLPROG_NETWORK_ROUTE_DEFAULT;
    for (uint8_t i = 0; i < _clientCapacity; ++i)
    {
        resetContext(_clients[i], false);
    }
    _ending = false;
    _deferredEndPending = false;
}

void FLProgNetworkHttpServer::clearHandlers()
{
    if (_legacyGroupMaster != nullptr)
    {
        _legacyGroupMaster->clearHandlers();
        _registrationError = _legacyGroupMaster->registrationError();
        return;
    }
    if (_webSocketCallbackDepth != 0 || _clearingHandlers)
    {
        _clearHandlersPending = true;
        return;
    }
    clearHandlersNow();
}

void FLProgNetworkHttpServer::clearHandlersNow()
{
    if (_clearingHandlers) return;
    _clearingHandlers = true;
    _clearHandlersPending = false;
    if (_clients != nullptr)
    {
        for (uint8_t i = 0; i < _clientCapacity; ++i)
        {
            ClientContext &ctx = _clients[i];
            notifyWebSocketDisconnect(i, ctx);
            if (ctx.used && (ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET || ctx.websocketUpgradePending))
            {
                FLProgNetworkTcpServer *owner = ctx.ownerServer != nullptr ? ctx.ownerServer : &_tcpServer;
                const uint8_t ownerSlot = ctx.ownerServer != nullptr ? ctx.ownerSlot : i;
                FLProgNetworkTcpServerClient *client = owner->client(ownerSlot);
                if (client != nullptr) client->stop();
                resetContext(ctx, false);
            }
        }
    }
    _handlerCount = 0;
    _notFoundCallback = nullptr;
    _webSocketCallback = nullptr;
    _webSocketRequestValidator = nullptr;
    _clearingHandlers = false;
    _clearHandlersPending = false;
}

bool FLProgNetworkHttpServer::addHandler(
    const char *uriValue,
    FLProgNetworkHttpServerCallback callback,
    uint8_t methodValue)
{
    if (_legacyGroupMaster != nullptr)
    {
        const bool result = _legacyGroupMaster->addHandler(uriValue, callback, methodValue);
        _registrationError = _legacyGroupMaster->registrationError();
        return result;
    }
    if (callback == nullptr)
    {
        _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID;
        return false;
    }
    if (uriValue == nullptr) uriValue = "";
    char normalized[FLPROG_HTTP_SERVER_MAX_URI_LENGTH + 1];
    if (uriValue[0] == 0)
    {
        copyBounded(normalized, sizeof(normalized), "/");
    }
    else if (uriValue[0] == '/')
    {
        if (strlen(uriValue) > FLPROG_HTTP_SERVER_MAX_URI_LENGTH)
        { _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID; return false; }
        copyBounded(normalized, sizeof(normalized), uriValue);
    }
    else
    {
        const size_t length = strlen(uriValue);
        if (length + 1 > FLPROG_HTTP_SERVER_MAX_URI_LENGTH)
        { _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID; return false; }
        normalized[0] = '/';
        memcpy(normalized + 1, uriValue, length + 1);
    }

    // Repeated legacy route declarations across STA/AP/W5500 objects are
    // idempotent. Dispatch historically selected the first matching handler.
    for (uint8_t i = 0; i < _handlerCount; ++i)
    {
        if (_handlers[i].method == methodValue && equalsIgnoreCase(_handlers[i].uri, normalized))
        {
            _registrationError = FLPROG_HTTP_SERVER_REGISTER_OK;
            return true;
        }
    }
    if (_handlerCount >= FLPROG_HTTP_SERVER_MAX_HANDLERS)
    {
        _registrationError = FLPROG_HTTP_SERVER_REGISTER_CAPACITY;
        return false;
    }
    if (_handlerCount >= _handlerCapacity)
    {
        uint16_t requested = _handlerCapacity == 0 ? 2U : (uint16_t)_handlerCapacity * 2U;
        if (requested > FLPROG_HTTP_SERVER_MAX_HANDLERS) requested = FLPROG_HTTP_SERVER_MAX_HANDLERS;
        if (requested > 255U) requested = 255U;
        const uint8_t capacity = (uint8_t)requested;
        Handler *replacement = new (std::nothrow) Handler[capacity];
        if (replacement == nullptr)
        {
            _registrationError = FLPROG_HTTP_SERVER_REGISTER_MEMORY;
            return false;
        }
        for (uint8_t i = 0; i < _handlerCount; ++i) replacement[i] = _handlers[i];
        delete[] _handlers;
        _handlers = replacement;
        _handlerCapacity = capacity;
    }

    Handler &handler = _handlers[_handlerCount++];
    copyBounded(handler.uri, sizeof(handler.uri), normalized);
    handler.method = methodValue;
    handler.callback = callback;
    _registrationError = FLPROG_HTTP_SERVER_REGISTER_OK;
    return true;
}

bool FLProgNetworkHttpServer::addHandler(
    const char *uriValue,
    FLProgNetworkHttpServerCallback callback,
    const char *methodValue)
{
    const uint8_t code = getHttpMethodCode(methodValue);
    if (code == FLPROG_WEB_SERVER_UNKNOWN)
    {
        _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID;
        return false;
    }
    return addHandler(uriValue, callback, code);
}

bool FLProgNetworkHttpServer::addWebSocketHandler(
    const char *uriValue,
    FLProgNetworkWebSocketCallback callback)
{
    if (_legacyGroupMaster != nullptr)
    {
        const bool result = _legacyGroupMaster->addWebSocketHandler(uriValue, callback);
        _registrationError = _legacyGroupMaster->registrationError();
        return result;
    }
#if !FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET
    (void)uriValue; (void)callback;
    _registrationError = FLPROG_HTTP_SERVER_REGISTER_WEBSOCKET_UNAVAILABLE;
    return false;
#else
#if FLPROG_HTTP_SERVER_MAX_CLIENTS < 2
    (void)uriValue; (void)callback;
    _registrationError = FLPROG_HTTP_SERVER_REGISTER_WEBSOCKET_UNAVAILABLE;
    return false;
#endif
#if FLPROG_HTTP_SERVER_MAX_HEADERS < 4
    (void)uriValue; (void)callback;
    _registrationError = FLPROG_HTTP_SERVER_REGISTER_WEBSOCKET_UNAVAILABLE;
    return false;
#endif
    if (callback == nullptr)
    { _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID; return false; }
    if (_webSocketCallback != nullptr)
    {
        if (uriValue == nullptr) uriValue = "";
        char normalized[FLPROG_HTTP_SERVER_MAX_URI_LENGTH + 1];
        if (uriValue[0] == 0) copyBounded(normalized, sizeof(normalized), "/");
        else if (uriValue[0] == '/')
        {
            if (strlen(uriValue) > FLPROG_HTTP_SERVER_MAX_URI_LENGTH)
            { _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID; return false; }
            copyBounded(normalized, sizeof(normalized), uriValue);
        }
        else
        {
            const size_t length = strlen(uriValue);
            if (length + 1 > FLPROG_HTTP_SERVER_MAX_URI_LENGTH)
            { _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID; return false; }
            normalized[0] = '/';
            memcpy(normalized + 1, uriValue, length + 1);
        }
        for (uint8_t i = 0; i < _handlerCount; ++i)
        {
            if (_handlers[i].method == WS_HANDLER_METHOD &&
                equalsIgnoreCase(_handlers[i].uri, normalized))
            { _registrationError = FLPROG_HTTP_SERVER_REGISTER_OK; return true; }
        }
        _registrationError = FLPROG_HTTP_SERVER_REGISTER_INVALID;
        return false;
    }
    if (_running && _clientCapacity < 2)
    { _registrationError = FLPROG_HTTP_SERVER_REGISTER_WEBSOCKET_UNAVAILABLE; return false; }
    if (!addHandler(uriValue, webSocketRouteMarker, WS_HANDLER_METHOD)) return false;
    _webSocketCallback = callback;
    return true;
#endif
}

bool FLProgNetworkHttpServer::isWebSocketRoute(const char *uriValue) const
{
    if (_webSocketCallback == nullptr || uriValue == nullptr) return false;
    for (uint8_t i = 0; i < _handlerCount; ++i)
    {
        if (_handlers[i].method == WS_HANDLER_METHOD &&
            equalsIgnoreCase(_handlers[i].uri, uriValue)) return true;
    }
    return false;
}

bool FLProgNetworkHttpServer::hasWebSocketHeader(
    const ClientContext &ctx,
    uint8_t index) const
{
    return index < ctx.headerCount && ctx.headers[index].value[0] != 0;
}

void FLProgNetworkHttpServer::notifyWebSocket(
    uint32_t sessionId,
    uint8_t event,
    const uint8_t *payload,
    uint16_t length)
{
    FLProgNetworkWebSocketCallback callback = _webSocketCallback;
    if (callback == nullptr) return;
    ++_webSocketCallbackDepth;
    callback(this, sessionId, event, payload, length);
    --_webSocketCallbackDepth;
    if (_webSocketCallbackDepth == 0 && _clearHandlersPending && !_clearingHandlers)
        clearHandlersNow();
}

void FLProgNetworkHttpServer::notifyWebSocketDisconnect(
    uint8_t clientId,
    ClientContext &ctx)
{
    (void)clientId;
    if (ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET &&
        ctx.websocket.connectedNotified &&
        !ctx.websocket.disconnectNotified)
    {
        ctx.websocket.disconnectNotified = 1;
        ctx.websocket.phase = WS_STATE_CLOSING;
        notifyWebSocket(ctx.websocket.sessionId,
            FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_DISCONNECT, nullptr, 0);
    }
}

FLProgNetworkHttpServer::ClientContext *
FLProgNetworkHttpServer::findWebSocketSession(uint32_t sessionId)
{
    if (sessionId == 0 || _clients == nullptr) return nullptr;
    for (uint8_t i = 0; i < _clientCapacity; ++i)
    {
        ClientContext &ctx = _clients[i];
        if (ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET &&
            ctx.websocket.phase == WS_STATE_CONNECTED &&
            ctx.websocket.sessionId == sessionId) return &ctx;
    }
    return nullptr;
}

bool FLProgNetworkHttpServer::queueWebSocketFrame(
    ClientContext &ctx,
    uint8_t opcode,
    const uint8_t *payload,
    uint16_t length)
{
    const uint16_t payloadLimit = (opcode & 0x08U)
        ? 125U
        : (uint16_t)FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES;
    if (ctx.responseOffset < ctx.responseLength ||
        length > payloadLimit ||
        (length != 0 && payload == nullptr)) return false;
    uint16_t headerLength = 2;
    if (length >= 126) headerLength = 4;
    if ((size_t)headerLength + length > FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES) return false;
    uint8_t *output = reinterpret_cast<uint8_t *>(ctx.response);
    output[0] = (uint8_t)(0x80U | (opcode & 0x0FU));
    if (length < 126)
    {
        output[1] = (uint8_t)length;
    }
    else
    {
        output[1] = 126;
        output[2] = (uint8_t)(length >> 8);
        output[3] = (uint8_t)length;
    }
    if (length) memcpy(output + headerLength, payload, length);
    ctx.responseLength = (uint16_t)(headerLength + length);
    ctx.responseOffset = 0;
    ctx.responseStructured = 0;
    return true;
}

bool FLProgNetworkHttpServer::sendWebSocketText(
    uint32_t sessionId,
    const char *payload,
    uint16_t length)
{
    if (payload == nullptr && length != 0) return false;
    ClientContext *found = findWebSocketSession(sessionId);
    if (found == nullptr) return false;
    ClientContext &ctx = *found;
    if (payload != nullptr && !wsValidUtf8(reinterpret_cast<const uint8_t *>(payload), length))
        return false;
    if (!queueWebSocketFrame(ctx, 1, reinterpret_cast<const uint8_t *>(payload), length)) return false;
    ctx.lastActivityAt = millis();
    return true;
}

bool FLProgNetworkHttpServer::sendWebSocketBinary(
    uint32_t sessionId,
    const uint8_t *payload,
    uint16_t length)
{
    ClientContext *found = findWebSocketSession(sessionId);
    if (found == nullptr) return false;
    ClientContext &ctx = *found;
    if (!queueWebSocketFrame(ctx, 2, payload, length)) return false;
    ctx.lastActivityAt = millis();
    return true;
}

bool FLProgNetworkHttpServer::closeWebSocket(uint32_t sessionId, uint16_t code)
{
    ClientContext *found = findWebSocketSession(sessionId);
    if (found == nullptr || !wsValidCloseCode(code)) return false;
    ClientContext &ctx = *found;
    const uint8_t payload[2] = {(uint8_t)(code >> 8), (uint8_t)code};
    if (!queueWebSocketFrame(ctx, 8, payload, sizeof(payload))) return false;
    ctx.websocket.phase = WS_STATE_CLOSING;
    ctx.websocket.closeAfterWrite = 2; // drain Close, then wait briefly for peer Close
    ctx.lastActivityAt = millis();
    return true;
}

void FLProgNetworkHttpServer::resetContext(ClientContext &ctx, bool usedValue)
{
#if FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET
    static_assert(sizeof(ClientContext::WebSocketScratch) <= FLPROG_HTTP_SERVER_MAX_REQUEST_LINE + 1,
                  "WebSocket state must fit the existing HTTP request-line storage");
    static_assert(FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES <= FLPROG_HTTP_SERVER_MAX_BODY_BYTES,
                  "WebSocket message limit must fit the existing HTTP body buffer");
    static_assert(FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES + 4U <= FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES,
                  "WebSocket frame must fit the existing HTTP response buffer");
#endif
    memset(&ctx, 0, sizeof(ctx));
    ctx.used = usedValue;
    ctx.state = usedValue ? FLPROG_HTTP_SERVER_STATE_REQUEST_LINE : FLPROG_HTTP_SERVER_STATE_IDLE;
    ctx.method = FLPROG_WEB_SERVER_UNKNOWN;
    if (usedValue)
    {
        ctx.startedAt = millis();
        ctx.lastActivityAt = ctx.startedAt;
    }
}

void FLProgNetworkHttpServer::pool()
{
    // Defer end requested by a WebSocket callback until client processing from
    // the previous pool pass has fully unwound.
    if (_deferredEndPending && _webSocketCallbackDepth == 0 && !_ending)
    {
        _deferredEndPending = false;
        end();
        return;
    }
    if (_legacyGroupMaster != nullptr)
    {
        poolLegacyGroupFollower();
        return;
    }

    // WS02 legacy generated-code auto-start.
    // FLProgWebServer(source, port) historically had no explicit begin()
    // call in generated sketches, so start only when source becomes ready.
    if (!_running && _legacyAutoStart)
    {
        if (_legacyNetwork == nullptr)
        {
            return;
        }

        const uint8_t legacyModeBeforeStart = _legacyNetwork->networkMode();
        const bool legacyWifiMode = legacyModeBeforeStart == FLPROG_NETWORK_MODE_WIFI;
        const bool legacyStaReady = legacyWifiMode && _legacyNetwork->wifiIsReady();
        const bool legacyApReady = legacyWifiMode && _legacyNetwork->accessPointIsReady();
        if (legacyWifiMode ? (!legacyStaReady && !legacyApReady) : !_legacyNetwork->isReady())
        {
            return;
        }

        // WS09/AP runtime compatibility:
        // A generated project may have independent Wi-Fi and W5500 WebServer
        // objects, while one Wi-Fi interface can itself operate as STA+SoftAP.
        // For Wi-Fi+AP choose whichever Wi-Fi side is currently ready as the
        // primary listener; the other side is attached below as a lightweight
        // route-fixed TCP listener sharing the same HTTP parser context.
        uint8_t legacyRoute = FLPROG_NETWORK_ROUTE_DEFAULT;
        const uint8_t legacyMode = _legacyNetwork->networkMode();

        if (legacyMode == FLPROG_NETWORK_MODE_WIFI)
        {
            // Prefer STA whenever it is usable; otherwise start on a ready AP.
            // clientMode describes configuration, not current readiness.
            if (!legacyStaReady && legacyApReady)
            {
                legacyRoute = FLPROG_NETWORK_ROUTE_WIFI_AP;
            }
            else
            {
                legacyRoute = FLPROG_NETWORK_ROUTE_WIFI;
            }
        }
        else if (legacyMode == FLPROG_NETWORK_MODE_ETHERNET)
        {
            legacyRoute = FLPROG_NETWORK_ROUTE_ETHERNET;
        }

        if (!begin(
                *_legacyNetwork,
                _port,
                legacyRoute,
                1))
        {
            return;
        }

        // On ESP8266 keep one large legacy HTTP parsing context for STA+SoftAP.
        // The two TCP listeners are serialized through that context below.
    }

    if (!_running || _clients == nullptr) return;

    // Runtime SoftAP enable must not grow the legacy parser from one
    // ClientContext to two. Keep one parser context and serialize STA/AP.
    const bool legacyDualWifiNow =
        _legacyAutoStart &&
        _legacyNetwork != nullptr &&
        _legacyNetwork->networkMode() == FLPROG_NETWORK_MODE_WIFI &&
        _legacyNetwork->accessPointMode();

    // A legacy STA+AP WebServer can auto-start while only the AP personality
    // is reported ready. If that AP route has no TCP transport yet, do not
    // leave the single server permanently bound to a dead route once STA
    // becomes available. Move the primary listener to STA; the AP is attached
    // below as the existing secondary listener when it is usable.
    if (legacyDualWifiNow &&
        _route == FLPROG_NETWORK_ROUTE_WIFI_AP &&
        _legacyNetwork->wifiIsReady() &&
        _tcpServer.boundTransportId() == FLPROG_TRANSPORT_NONE)
    {
        _route = FLPROG_NETWORK_ROUTE_WIFI;
        _tcpServer.setRoute(FLPROG_NETWORK_ROUTE_WIFI);
    }

    // AP04-fix1: once the other Wi-Fi personality becomes ready, add a second
    // route-fixed TCP listener on the same port. The HTTP handlers/callbacks
    // remain shared by this single legacy WebServer object.
    if (legacyDualWifiNow && _clientCapacity >= 1)
    {
        uint8_t secondaryRoute = FLPROG_NETWORK_ROUTE_DEFAULT;
        bool secondaryReady = false;
        if (_route == FLPROG_NETWORK_ROUTE_WIFI)
        {
            secondaryRoute = FLPROG_NETWORK_ROUTE_WIFI_AP;
            secondaryReady = _legacyNetwork->accessPointIsReady();
        }
        else if (_route == FLPROG_NETWORK_ROUTE_WIFI_AP)
        {
            secondaryRoute = FLPROG_NETWORK_ROUTE_WIFI;
            secondaryReady = _legacyNetwork->wifiIsReady();
        }

        if (secondaryReady &&
            secondaryRoute != FLPROG_NETWORK_ROUTE_DEFAULT &&
            _legacySecondaryTcpServer == nullptr)
        {
            FLProgNetworkTcpServer *secondary = new (std::nothrow) FLProgNetworkTcpServer();
            if (secondary != nullptr)
            {
                // AP_SHARED_SAME_PORT_FIX1:
                // STA and SoftAP expose the same legacy Web interface on the same
                // configured TCP port. The listeners are route-fixed, so the local
                // endpoint is distinguished by interface/IP rather than by port.
                const uint16_t secondaryPort = _port;
                if (secondary->beginChild(*_legacyNetwork, secondaryPort, secondaryRoute, _maxClients))
                {
                    _legacySecondaryTcpServer = secondary;
                    _legacySecondaryRoute = secondaryRoute;
                }
                else
                {
                    delete secondary;
                }
            }
        }
    }

    // The child listener is pooled by the parent HTTP service because it is
    // intentionally not registered as a separate managed service.
    if (_legacySecondaryTcpServer != nullptr)
    {
        _legacySecondaryTcpServer->pool();
    }
    for (uint8_t i = 0; i < _sharedListenerCount; ++i)
    {
        if (_sharedListeners[i] != nullptr)
        {
            _sharedListeners[i]->pool();
        }
    }


    if (_skipCounter < _skippingEvents)
    {
        ++_skipCounter;
        return;
    }
    _skipCounter = 0;

    FLProgNetworkTcpServer *listeners[2 + FLPROG_HTTP_SERVER_MAX_SHARED_LISTENERS];
    uint8_t listenerClients[2 + FLPROG_HTTP_SERVER_MAX_SHARED_LISTENERS];
    uint8_t listenerCount = 0;
    listeners[listenerCount] = &_tcpServer;
    listenerClients[listenerCount++] = _maxClients;
    if (_legacySecondaryTcpServer != nullptr)
    {
        listeners[listenerCount] = _legacySecondaryTcpServer;
        listenerClients[listenerCount++] = _maxClients;
    }
    for (uint8_t i = 0; i < _sharedListenerCount; ++i)
    {
        if (_sharedListeners[i] != nullptr)
        {
            listeners[listenerCount] = _sharedListeners[i];
            listenerClients[listenerCount++] = _maxClients;
        }
    }

    bool claimed[FLPROG_HTTP_SERVER_MAX_CLIENTS] = {false};
    // Release stale ownership first. Timestamp and slot generation together
    // separate TCP clients that reuse the same listener slot within one tick.
    for (uint8_t i = 0; i < _clientCapacity; ++i)
    {
        ClientContext &ctx = _clients[i];
        if (ctx.ownerServer == nullptr) continue;
        FLProgNetworkTcpServerClient *client = ctx.ownerServer->client(ctx.ownerSlot);
        if (client == nullptr || !client->active() || client->acceptedAt() != ctx.observedAcceptedAt ||
            client->acceptGeneration() != ctx.observedAcceptGeneration)
        {
            notifyWebSocketDisconnect(i, ctx);
            resetContext(ctx, false);
            _events |= FLPROG_HTTP_SERVER_EVENT_CLIENT_CLOSED;
        }
        else claimed[i] = true;
    }

    for (uint8_t li = 0; li < listenerCount; ++li)
    {
        for (uint8_t remoteSlot = 0; remoteSlot < listenerClients[li]; ++remoteSlot)
        {
            FLProgNetworkTcpServerClient *client = listeners[li]->client(remoteSlot);
            if (client == nullptr || !client->active()) continue;
            int8_t contextIndex = -1;
            for (uint8_t i = 0; i < _clientCapacity; ++i)
            {
                ClientContext &ctx = _clients[i];
                if (ctx.ownerServer == listeners[li] && ctx.ownerSlot == remoteSlot &&
                    ctx.observedAcceptedAt == client->acceptedAt() &&
                    ctx.observedAcceptGeneration == client->acceptGeneration())
                { contextIndex = (int8_t)i; break; }
            }
            if (contextIndex < 0)
            {
                for (uint8_t i = 0; i < _clientCapacity; ++i)
                {
                    if (!claimed[i]) { contextIndex = (int8_t)i; break; }
                }
                if (contextIndex < 0) continue; // no free parser; TCP client waits
                ClientContext &ctx = _clients[(uint8_t)contextIndex];
                resetContext(ctx, true);
                ctx.ownerServer = listeners[li];
                ctx.ownerSlot = remoteSlot;
            }
            const uint8_t contextId = (uint8_t)contextIndex;
            ClientContext &ctx = _clients[contextId];
            updateClient(contextId, *client);
            ctx.observedAcceptedAt = client->acceptedAt();
            ctx.observedAcceptGeneration = client->acceptGeneration();
            claimed[contextId] = true;
        }
    }
}

void FLProgNetworkHttpServer::updateClient(
    uint8_t slot,
    FLProgNetworkTcpServerClient &client)
{
    ClientContext &ctx = _clients[slot];

    if (ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET)
    {
#if FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET
        processWebSocket(slot, client, ctx);
#else
        client.stop();
        notifyWebSocketDisconnect(slot, ctx);
        ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
#endif
        return;
    }

    if (ctx.state == FLPROG_HTTP_SERVER_STATE_SENDING)
    {
        // Bound a stalled response too. An error response cannot be queued on
        // a blocked writer; close the client so the shared STA/AP slot recovers.
        if (ctx.responseOffset < ctx.responseLength && _requestTimeoutMs != 0 &&
            (uint32_t)(millis() - ctx.lastActivityAt) >= _requestTimeoutMs)
        {
            _timeoutCount++;
            _events |= FLPROG_HTTP_SERVER_EVENT_TIMEOUT;
            _error = FLPROG_HTTP_SERVER_ERROR_TIMEOUT;
            ctx.error = FLPROG_HTTP_SERVER_ERROR_TIMEOUT;
            client.stop();
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            return;
        }
        flushResponse(slot, client, ctx);
        return;
    }
    if (ctx.state == FLPROG_HTTP_SERVER_STATE_CLOSING || ctx.state == FLPROG_HTTP_SERVER_STATE_ERROR)
    {
        return;
    }

    if (
        _requestTimeoutMs != 0 &&
        (uint32_t)(millis() - ctx.lastActivityAt) >= _requestTimeoutMs)
    {
        _timeoutCount++;
        _events |= FLPROG_HTTP_SERVER_EVENT_TIMEOUT;
        queueProtocolError(slot, ctx, 408, FLPROG_HTTP_SERVER_ERROR_TIMEOUT);
        return;
    }

    _legacyProcessingClient = &client;
    processInput(slot, client, ctx);
    _legacyProcessingClient = nullptr;
}

void FLProgNetworkHttpServer::processInput(
    uint8_t slot,
    FLProgNetworkTcpServerClient &client,
    ClientContext &ctx)
{
    uint16_t work = 0;
    while (
        work < _readBudget &&
        client.available() > 0 &&
        ctx.state != FLPROG_HTTP_SERVER_STATE_SENDING &&
        ctx.state != FLPROG_HTTP_SERVER_STATE_CLOSING &&
        ctx.state != FLPROG_HTTP_SERVER_STATE_ERROR)
    {
        const int value = client.read();
        if (value < 0) break;
        ctx.lastActivityAt = millis();
        ++work;
        if (!feedByte(slot, ctx, (uint8_t)value)) break;
    }
}

bool FLProgNetworkHttpServer::feedByte(uint8_t slot, ClientContext &ctx, uint8_t value)
{
    if (ctx.state == FLPROG_HTTP_SERVER_STATE_BODY)
    {
        if (ctx.bodyReceived >= ctx.contentLength)
        {
            dispatch(slot, ctx);
            return true;
        }
        if (ctx.bodyReceived >= FLPROG_HTTP_SERVER_MAX_BODY_BYTES)
        {
            queueProtocolError(slot, ctx, 413, FLPROG_HTTP_SERVER_ERROR_BODY_TOO_LARGE);
            return false;
        }
        ctx.body[ctx.bodyReceived++] = value;
        if (ctx.bodyReceived == ctx.contentLength)
        {
            ctx.body[ctx.bodyReceived] = 0;
            dispatch(slot, ctx);
        }
        return true;
    }

    if (ctx.state != FLPROG_HTTP_SERVER_STATE_REQUEST_LINE &&
        ctx.state != FLPROG_HTTP_SERVER_STATE_HEADERS)
    {
        return true;
    }

    if (ctx.state == FLPROG_HTTP_SERVER_STATE_HEADERS)
    {
        ++ctx.headerBytes;
        if (ctx.headerBytes > FLPROG_HTTP_SERVER_MAX_HEADER_BYTES)
        {
            queueProtocolError(slot, ctx, 431, FLPROG_HTTP_SERVER_ERROR_HEADERS_TOO_LARGE);
            return false;
        }
    }

    if (value == '\r') return true;
    if (value == '\n')
    {
        ctx.line[ctx.lineLength] = 0;
        const bool result = consumeLine(slot, ctx);
        ctx.lineLength = 0;
        if (ctx.responseStructured != 2) ctx.line[0] = 0;
        return result;
    }

    if (ctx.lineLength >= FLPROG_HTTP_SERVER_MAX_REQUEST_LINE)
    {
        queueProtocolError(slot, ctx, 414, FLPROG_HTTP_SERVER_ERROR_LINE_TOO_LONG);
        return false;
    }
    ctx.line[ctx.lineLength++] = (char)value;
    return true;
}

bool FLProgNetworkHttpServer::consumeLine(uint8_t slot, ClientContext &ctx)
{
    if (ctx.state == FLPROG_HTTP_SERVER_STATE_REQUEST_LINE)
    {
        if (!parseRequestLine(ctx))
        {
            queueProtocolError(slot, ctx, 400, FLPROG_HTTP_SERVER_ERROR_REQUEST_LINE);
            return false;
        }
        ctx.state = FLPROG_HTTP_SERVER_STATE_HEADERS;
        return true;
    }

    if (ctx.state == FLPROG_HTTP_SERVER_STATE_HEADERS)
    {
        if (ctx.lineLength == 0)
        {
            return finishHeaders(slot, ctx);
        }
        if (!parseHeaderLine(ctx))
        {
            if (ctx.error == FLPROG_HTTP_SERVER_ERROR_UNSUPPORTED_TRANSFER)
            {
                _rejectedBodyCount++;
                _events |= FLPROG_HTTP_SERVER_EVENT_BODY_REJECTED;
                queueProtocolError(slot, ctx, 501, ctx.error);
            }
            else if (ctx.error == FLPROG_HTTP_SERVER_ERROR_TOO_MANY_HEADERS)
            {
                queueProtocolError(slot, ctx, 431, ctx.error);
            }
            else
            {
                const uint8_t errorCode = ctx.error == FLPROG_HTTP_SERVER_ERROR_BAD_LENGTH
                    ? FLPROG_HTTP_SERVER_ERROR_BAD_LENGTH
                    : FLPROG_HTTP_SERVER_ERROR_BAD_HEADER;
                queueProtocolError(slot, ctx, 400, errorCode);
            }
            return false;
        }
    }
    return true;
}

bool FLProgNetworkHttpServer::parseRequestLine(ClientContext &ctx)
{
    char *firstSpace = strchr(ctx.line, ' ');
    if (firstSpace == nullptr) return false;
    *firstSpace = 0;
    char *target = firstSpace + 1;
    char *secondSpace = strchr(target, ' ');
    if (secondSpace == nullptr) return false;
    *secondSpace = 0;
    const char *version = secondSpace + 1;

    // A request line has exactly one HTTP-version token. Do not let atoi()
    // silently accept a valid prefix such as "HTTP/1.1 trailing-data": that
    // would make malformed requests indistinguishable from HTTP/1.1.
    if (strncmp(version, "HTTP/", 5) != 0 ||
        version[5] < '0' || version[5] > '9' ||
        version[6] != '.' ||
        version[7] < '0' || version[7] > '9' ||
        version[8] != 0)
    {
        return false;
    }
    const int major = version[5] - '0';
    const int minor = version[7] - '0';

    copyBounded(ctx.methodName, sizeof(ctx.methodName), ctx.line);
    ctx.method = getHttpMethodCode(ctx.methodName);
    ctx.httpMajor = (uint8_t)major;
    ctx.httpMinor = (uint8_t)minor;

    const size_t targetLength = strlen(target);
    if (targetLength == 0 || targetLength > FLPROG_HTTP_SERVER_MAX_URI_LENGTH) return false;
    char targetCopy[FLPROG_HTTP_SERVER_MAX_URI_LENGTH + 1];
    copyBounded(targetCopy, sizeof(targetCopy), target);
    char *query = strchr(targetCopy, '?');
    if (query != nullptr)
    {
        *query++ = 0;
        if (!parseArguments(ctx, query)) return false;
    }
    if (targetCopy[0] == 0) copyBounded(ctx.uri, sizeof(ctx.uri), "/");
    else copyBounded(ctx.uri, sizeof(ctx.uri), targetCopy);
    return true;
}

bool FLProgNetworkHttpServer::parseHeaderLine(ClientContext &ctx)
{
    char *colon = strchr(ctx.line, ':');
    if (colon == nullptr)
    {
        ctx.error = FLPROG_HTTP_SERVER_ERROR_BAD_HEADER;
        return false;
    }
    *colon = 0;
    char *value = colon + 1;
    while (*value == ' ' || *value == '\t') ++value;

    size_t keyLength = strlen(ctx.line);
    while (keyLength > 0 && (ctx.line[keyLength - 1] == ' ' || ctx.line[keyLength - 1] == '\t'))
        ctx.line[--keyLength] = 0;

    size_t valueLength = strlen(value);
    while (valueLength > 0 && (value[valueLength - 1] == ' ' || value[valueLength - 1] == '\t'))
        value[--valueLength] = 0;

    if (keyLength == 0)
    {
        ctx.error = FLPROG_HTTP_SERVER_ERROR_BAD_HEADER;
        return false;
    }

    const bool isHost = equalsIgnoreCase(ctx.line, "Host");
    const bool isOrigin = equalsIgnoreCase(ctx.line, "Origin");
    const bool isContentType = equalsIgnoreCase(ctx.line, "Content-Type");
    const bool isContentLength = equalsIgnoreCase(ctx.line, "Content-Length");
    const bool isTransferEncoding = equalsIgnoreCase(ctx.line, "Transfer-Encoding");
    const bool isProtocolCritical =
        isHost || isContentType || isContentLength || isTransferEncoding;

    // WS03B legacy browser compatibility:
    //
    // Modern Chromium/Edge sends many request headers and some values (most
    // notably Accept/User-Agent/client-hint headers) can exceed the bounded
    // storage limits chosen for ESP8266. Historical FLProgWebServer did not
    // require every browser header to be retained in RAM.
    //
    // Therefore, in legacy FLProgWebServer(source, port) mode:
    //   * protocol-critical headers are always parsed below;
    //   * optional headers are stored only while they fit the bounded table;
    //   * oversized or surplus OPTIONAL headers are ignored, not rejected.
    //
    // Native FLProgNetworkHttpServer mode remains strict and unchanged.
    const bool webSocketPath = isWebSocketRoute(ctx.uri);
    if (!webSocketPath && !_legacyAutoStart && !_browserHeaderCompatibility)
    {
        if (keyLength > FLPROG_HTTP_SERVER_MAX_HEADER_KEY_LENGTH ||
            valueLength > FLPROG_HTTP_SERVER_MAX_HEADER_VALUE_LENGTH)
        {
            ctx.error = FLPROG_HTTP_SERVER_ERROR_BAD_HEADER;
            return false;
        }
        if (ctx.headerCount >= FLPROG_HTTP_SERVER_MAX_HEADERS)
        {
            ctx.error = FLPROG_HTTP_SERVER_ERROR_TOO_MANY_HEADERS;
            return false;
        }
    }

    // Parse headers that affect protocol/body handling even if the bounded
    // legacy header table is already full.
    if (isHost)
    {
        if (ctx.hostSeen || valueLength > FLPROG_HTTP_SERVER_MAX_HOST_LENGTH)
        { ctx.error = FLPROG_HTTP_SERVER_ERROR_BAD_HEADER; return false; }
        ctx.hostSeen = true;
        copyBounded(ctx.host, sizeof(ctx.host), value);
    }
    else if (isOrigin && isWebSocketRoute(ctx.uri))
    {
        if (ctx.originSeen || valueLength > FLPROG_HTTP_SERVER_MAX_HEADER_VALUE_LENGTH)
        { ctx.error = FLPROG_HTTP_SERVER_ERROR_BAD_HEADER; return false; }
        ctx.originSeen = true;
        copyBounded(ctx.contentType, sizeof(ctx.contentType), value);
    }
    else if (isContentType)
    {
        if (!isWebSocketRoute(ctx.uri) || !ctx.originSeen)
            copyBounded(ctx.contentType, sizeof(ctx.contentType), value);
    }
    else if (isContentLength)
    {
        uint32_t length = 0;
        if (!parseUnsigned(value, length) ||
            (ctx.contentLengthSeen && ctx.contentLength != length))
        {
            ctx.error = FLPROG_HTTP_SERVER_ERROR_BAD_LENGTH;
            return false;
        }
        ctx.contentLength = length;
        ctx.contentLengthSeen = true;
    }
    else if (isTransferEncoding)
    {
        if (!equalsIgnoreCase(value, "identity"))
        {
            ctx.error = FLPROG_HTTP_SERVER_ERROR_UNSUPPORTED_TRANSFER;
            return false;
        }
    }

    // The registered WebSocket URI owns its small handshake-header set. Keep
    // those values in the existing bounded header table even if the browser
    // sends many optional headers; no per-client handshake buffer is added.
    if (isWebSocketRoute(ctx.uri))
    {
        int8_t wsIndex = -1;
        if (equalsIgnoreCase(ctx.line, "Upgrade")) wsIndex = 0;
        else if (equalsIgnoreCase(ctx.line, "Connection")) wsIndex = 1;
        else if (equalsIgnoreCase(ctx.line, "Sec-WebSocket-Key")) wsIndex = 2;
        else if (equalsIgnoreCase(ctx.line, "Sec-WebSocket-Version")) wsIndex = 3;
        if (wsIndex >= 0)
        {
            FLProgNetworkHttpServerPair &pair = ctx.headers[(uint8_t)wsIndex];
            if (keyLength > FLPROG_HTTP_SERVER_MAX_HEADER_KEY_LENGTH ||
                valueLength > FLPROG_HTTP_SERVER_MAX_HEADER_VALUE_LENGTH ||
                pair.key[0] != 0)
            {
                ctx.error = FLPROG_HTTP_SERVER_ERROR_BAD_HEADER;
                return false;
            }
            copyBounded(pair.key, sizeof(pair.key), ctx.line);
            copyBounded(pair.value, sizeof(pair.value), value);
            if (ctx.headerCount < (uint8_t)(wsIndex + 1))
                ctx.headerCount = (uint8_t)(wsIndex + 1);
        }
        // The first four header records are reserved for the handshake.
        // Optional browser headers must never overwrite them, even when the
        // configured retained-header table is exactly four entries.
        return true;
    }

    // Bounded header retention.
    //
    // In legacy mode an optional header that does not fit is deliberately
    // skipped to preserve RAM and old-browser compatibility. Critical fields
    // above have already been interpreted even if they cannot be retained.
    const bool fitsStorage =
        keyLength <= FLPROG_HTTP_SERVER_MAX_HEADER_KEY_LENGTH &&
        valueLength <= FLPROG_HTTP_SERVER_MAX_HEADER_VALUE_LENGTH &&
        ctx.headerCount < FLPROG_HTTP_SERVER_MAX_HEADERS;

    if (fitsStorage)
    {
        FLProgNetworkHttpServerPair &pair = ctx.headers[ctx.headerCount++];
        copyBounded(pair.key, sizeof(pair.key), ctx.line);
        copyBounded(pair.value, sizeof(pair.value), value);
    }
    else if (equalsIgnoreCase(ctx.line, "Accept-Encoding"))
    {
        // Keep content-negotiation even after Chromium fills the optional
        // table. Reuse the last slot; no extra per-client RAM is allocated.
        const uint8_t slot = ctx.headerCount < FLPROG_HTTP_SERVER_MAX_HEADERS ? ctx.headerCount++ : FLPROG_HTTP_SERVER_MAX_HEADERS - 1;
        FLProgNetworkHttpServerPair &pair = ctx.headers[slot];
        copyBounded(pair.key, sizeof(pair.key), ctx.line);
        copyBounded(pair.value, sizeof(pair.value),
            valueLength <= FLPROG_HTTP_SERVER_MAX_HEADER_VALUE_LENGTH ? value : "identity");
    }
    else if (!_legacyAutoStart && !_browserHeaderCompatibility)
    {
        // Defensive fallback; native strict checks above should already have
        // returned the precise error.
        ctx.error = ctx.headerCount >= FLPROG_HTTP_SERVER_MAX_HEADERS
            ? FLPROG_HTTP_SERVER_ERROR_TOO_MANY_HEADERS
            : FLPROG_HTTP_SERVER_ERROR_BAD_HEADER;
        return false;
    }
    else if (isProtocolCritical)
    {
        // Critical value was successfully interpreted above. Not retaining
        // it in the optional header table is acceptable for the legacy path.
    }

    return true;
}

bool FLProgNetworkHttpServer::acceptWebSocketUpgrade(
    uint8_t clientId,
    ClientContext &ctx)
{
#if FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET && FLPROG_HTTP_SERVER_MAX_HEADERS >= 4
    uint8_t activeWebSockets = 0;
    for (uint8_t i = 0; i < _clientCapacity; ++i)
    {
        if (&_clients[i] == &ctx) continue;
        if (_clients[i].state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET ||
            _clients[i].websocketUpgradePending)
            ++activeWebSockets;
    }
    if (_clientCapacity < 2 || activeWebSockets >= (uint8_t)(_clientCapacity - 1U))
    {
        queueProtocolError(clientId, ctx, 503, FLPROG_HTTP_SERVER_ERROR_SERVICE_LIMIT);
        return false;
    }
    const char *upgrade = ctx.headers[0].value;
    const char *connection = ctx.headers[1].value;
    const char *key = ctx.headers[2].value;
    const char *version = ctx.headers[3].value;
    if (ctx.method != FLPROG_WEB_SERVER_GET ||
        ctx.httpMajor != 1 || ctx.httpMinor < 1 ||
        !ctx.hostSeen || ctx.host[0] == 0 ||
        !hasWebSocketHeader(ctx, 1) || !wsHasToken(connection, "upgrade") ||
        !hasWebSocketHeader(ctx, 2) || !wsValidKey(key) ||
        ctx.contentLength != 0)
    {
        queueProtocolError(clientId, ctx, 400, FLPROG_HTTP_SERVER_ERROR_BAD_HEADER);
        return false;
    }
    if (_webSocketRequestValidator != nullptr &&
        !_webSocketRequestValidator(this, ctx.host, ctx.originSeen ? ctx.contentType : nullptr))
    {
        queueProtocolError(clientId, ctx, 403, FLPROG_HTTP_SERVER_ERROR_BAD_HEADER);
        return false;
    }
    if (!hasWebSocketHeader(ctx, 3) || strcmp(version, "13") != 0)
    {
        const int length = snprintf(
            ctx.response,
            sizeof(ctx.response),
            "HTTP/1.1 426 Upgrade Required\r\n"
            "Connection: close\r\n"
            "Sec-WebSocket-Version: 13\r\n"
            "Content-Length: 0\r\n\r\n");
        if (length <= 0 || (size_t)length > FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES)
        {
            queueProtocolError(clientId, ctx, 400, FLPROG_HTTP_SERVER_ERROR_BAD_HEADER);
            return false;
        }
        ctx.responseLength = (uint16_t)length;
        ctx.responseOffset = 0;
        ctx.responseStructured = 0;
        ctx.lastActivityAt = millis();
        ctx.state = FLPROG_HTTP_SERVER_STATE_SENDING;
        return false;
    }
    if (!wsHasToken(upgrade, "websocket"))
    {
        queueProtocolError(clientId, ctx, 400, FLPROG_HTTP_SERVER_ERROR_BAD_HEADER);
        return false;
    }

    char material[61];
    const size_t keyLength = strlen(key);
    memcpy(material, key, keyLength);
    static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    memcpy(material + keyLength, guid, sizeof(guid) - 1);
    uint8_t digest[20];
    char accept[29];
    wsSha1(reinterpret_cast<const uint8_t *>(material), keyLength + sizeof(guid) - 1, digest);
    wsBase64Encode20(digest, accept);

    const int length = snprintf(
        ctx.response,
        sizeof(ctx.response),
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: %s\r\n\r\n",
        accept);
    if (length <= 0 || (size_t)length > FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES)
    {
        queueProtocolError(clientId, ctx, 500, FLPROG_HTTP_SERVER_ERROR_RESPONSE_TOO_LARGE);
        return false;
    }
    ctx.responseLength = (uint16_t)length;
    ctx.responseOffset = 0;
    ctx.responseStructured = 0;
    ctx.websocketUpgradePending = 1;
    ctx.lastActivityAt = millis();
    ctx.state = FLPROG_HTTP_SERVER_STATE_SENDING;
    ++_requestCount;
    _events |= FLPROG_HTTP_SERVER_EVENT_REQUEST;
    return true;
#else
    (void)clientId;
    (void)ctx;
    return false;
#endif
}

bool FLProgNetworkHttpServer::finishHeaders(uint8_t slot, ClientContext &ctx)
{
    if (ctx.error == FLPROG_HTTP_SERVER_ERROR_UNSUPPORTED_TRANSFER)
    {
        _rejectedBodyCount++;
        _events |= FLPROG_HTTP_SERVER_EVENT_BODY_REJECTED;
        queueProtocolError(slot, ctx, 501, ctx.error);
        return false;
    }
#if FLPROG_HTTP_SERVER_ENABLE_WEBSOCKET
    if (isWebSocketRoute(ctx.uri) && FLPROG_HTTP_SERVER_MAX_HEADERS >= 4 && ctx.headers[0].value[0] != 0 &&
        wsHasToken(ctx.headers[0].value, "websocket"))
    {
        if (!acceptWebSocketUpgrade(slot, ctx)) return false;
        return true;
    }
#endif
    if (ctx.contentLength > FLPROG_HTTP_SERVER_MAX_BODY_BYTES)
    {
        _rejectedBodyCount++;
        _events |= FLPROG_HTTP_SERVER_EVENT_BODY_REJECTED;
        queueProtocolError(slot, ctx, 413, FLPROG_HTTP_SERVER_ERROR_BODY_TOO_LARGE);
        return false;
    }
    if (ctx.contentLength != 0)
    {
        ctx.state = FLPROG_HTTP_SERVER_STATE_BODY;
        return true;
    }
    dispatch(slot, ctx);
    return true;
}

void FLProgNetworkHttpServer::urlDecodeInto(
    const char *source,
    size_t length,
    char *destination,
    size_t capacity) const
{
    if (destination == nullptr || capacity == 0) return;
    size_t out = 0;
    for (size_t i = 0; i < length && out + 1 < capacity; ++i)
    {
        char value = source[i];
        if (value == '+' ) value = ' ';
        else if (value == '%' && i + 2 < length)
        {
            const int high = hexValue(source[i + 1]);
            const int low = hexValue(source[i + 2]);
            if (high >= 0 && low >= 0)
            {
                value = (char)((high << 4) | low);
                i += 2;
            }
        }
        destination[out++] = value;
    }
    destination[out] = 0;
}

bool FLProgNetworkHttpServer::parseArguments(ClientContext &ctx, const char *query)
{
    if (query == nullptr || *query == 0) return true;
    // Embedded NUL cannot be represented by the fixed C-string arguments.
    // Reject it before decoding instead of accepting a truncated value.
    for (const char *p = query; *p; ++p)
        if (p[0] == '%' && p[1] == '0' && p[2] == '0') {
            ctx.error = FLPROG_HTTP_SERVER_ERROR_REQUEST_LINE;
            return false;
        }
    const char *cursor = query;
    while (*cursor != 0)
    {
        const char *amp = strchr(cursor, '&');
        const char *end = amp == nullptr ? cursor + strlen(cursor) : amp;
        const char *equal = nullptr;
        for (const char *p = cursor; p < end; ++p)
        {
            if (*p == '=') { equal = p; break; }
        }
        if (equal != nullptr)
        {
            if (ctx.argumentCount >= FLPROG_HTTP_SERVER_MAX_ARGUMENTS)
            {
                ctx.error = FLPROG_HTTP_SERVER_ERROR_TOO_MANY_ARGUMENTS;
                return false;
            }
            FLProgNetworkHttpServerArgument &arg = ctx.arguments[ctx.argumentCount++];
            urlDecodeInto(cursor, (size_t)(equal - cursor), arg.key, sizeof(arg.key));
            urlDecodeInto(equal + 1, (size_t)(end - equal - 1), arg.value, sizeof(arg.value));
        }
        if (amp == nullptr) break;
        cursor = amp + 1;
    }
    return true;
}

void FLProgNetworkHttpServer::dispatch(uint8_t slot, ClientContext &ctx)
{
    ctx.state = FLPROG_HTTP_SERVER_STATE_DISPATCH;
    _requestCount++;
    _events |= FLPROG_HTTP_SERVER_EVENT_REQUEST;
    ctx.responseLength = 0;
    ctx.responseOffset = 0;
    ctx.responseOverflow = false;
    ctx.responseStructured = false;
    _currentSlot = (int8_t)slot;

    // WS03A legacy mode: old FLProgWebServer callbacks wrote through a small
    // rolling buffer directly to the accepted TCP connection.
    _legacyDirectClient = _legacyAutoStart ? _legacyProcessingClient : nullptr;
    _legacyDirectResponse = false;
    _legacyDirectFailed = false;
    _legacyDirectBytes = 0;

    FLProgNetworkHttpServerCallback callback = nullptr;
    for (uint8_t i = 0; i < _handlerCount; ++i)
    {
        if (_handlers[i].method == ctx.method && equalsIgnoreCase(_handlers[i].uri, ctx.uri))
        {
            callback = _handlers[i].callback;
            break;
        }
    }

    if (callback != nullptr)
    {
        callback(this);
    }
    else
    {
        _notFoundCount++;
        _events |= FLPROG_HTTP_SERVER_EVENT_NOT_FOUND;
        if (_notFoundCallback != nullptr) _notFoundCallback(this);
        else sendDefault404Page();
    }

    // If legacy print()/println() streamed the response directly, it is
    // already complete. Do not force it back through the modern 2-KB buffer.
    if (_legacyAutoStart && _legacyDirectResponse)
    {
        if (_legacyDirectClient != nullptr)
        {
            _legacyDirectClient->flush();
            _legacyDirectClient->stop();
        }
        _legacyDirectClient = nullptr;
        _currentSlot = -1;
        ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
        _responseCount++;
        return;
    }

    _legacyDirectClient = nullptr;

    if (ctx.responseOverflow)
    {
        _responseOverflowCount++;
        _events |= FLPROG_HTTP_SERVER_EVENT_OVERFLOW;
        ctx.responseLength = 0;
        ctx.responseOffset = 0;
        ctx.responseOverflow = false;
        (void)buildStructuredResponse(ctx, 500, "text/plain", "response too large", 18, false);
        _error = FLPROG_HTTP_SERVER_ERROR_RESPONSE_TOO_LARGE;
    }
    else if (ctx.responseLength == 0)
    {
        (void)buildStructuredResponse(ctx, 200, "text/plain", "", 0, false);
    }

    _currentSlot = -1;
    ctx.lastActivityAt = millis();
    ctx.state = FLPROG_HTTP_SERVER_STATE_SENDING;
}

void FLProgNetworkHttpServer::queueProtocolError(
    uint8_t,
    ClientContext &ctx,
    int statusCode,
    uint8_t errorCode)
{
    _error = errorCode;
    ctx.error = errorCode;
    _badRequestCount++;
    _events |= FLPROG_HTTP_SERVER_EVENT_BAD_REQUEST;
    ctx.responseLength = 0;
    ctx.responseOffset = 0;
    ctx.responseOverflow = false;
    const char *reason = reasonPhrase(statusCode);
    (void)buildStructuredResponse(ctx, statusCode, "text/plain", reason, (uint32_t)strlen(reason), false);
    // Give even a 408 response its own write-progress window.
    ctx.lastActivityAt = millis();
    ctx.state = FLPROG_HTTP_SERVER_STATE_SENDING;
}

void FLProgNetworkHttpServer::flushResponse(
    uint8_t slot,
    FLProgNetworkTcpServerClient &client,
    ClientContext &ctx)
{
    if (ctx.responseOffset >= ctx.responseLength && ctx.responseStructured == 2 &&
        ctx.flash.offset < ctx.flash.length)
    {
        // Refill only the existing queue, and perform at most one bounded
        // write per pool iteration. Partial/zero writes keep the same chunk.
        size_t amount = ctx.flash.length - ctx.flash.offset;
        if (amount > _writeBudget) amount = _writeBudget;
        if (amount > 256U) amount = 256U;
        if (amount > FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES) amount = FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES;
        ctx.responseLength = 0;
        ctx.responseOffset = 0;
        if (!appendResponseProgmem(ctx, reinterpret_cast<const char *>(ctx.flash.data + ctx.flash.offset), amount))
        {
            client.stop(); ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING; return;
        }
        ctx.flash.offset += amount;
    }
    if (ctx.responseOffset >= ctx.responseLength)
    {
        if (ctx.websocketUpgradePending)
        {
            ++_nextWebSocketSession;
            if (_nextWebSocketSession == 0) ++_nextWebSocketSession;
            memset(&ctx.websocket, 0, sizeof(ctx.websocket));
            ctx.websocket.sessionId = _nextWebSocketSession;
            ctx.websocket.phase = WS_STATE_CONNECTED;
            ctx.websocket.connectedNotified = 1;
            // Do not expose the WebSocket session until the complete 101
            // handshake has drained to the same accepted TCP client.
            ctx.responseLength = 0;
            ctx.responseOffset = 0;
            ctx.responseStructured = 0;
            ctx.websocketUpgradePending = 0;
            ctx.state = FLPROG_HTTP_SERVER_STATE_WEBSOCKET;
            notifyWebSocket(ctx.websocket.sessionId,
                FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_CONNECT, nullptr, 0);
            return;
        }
        client.stop();
        ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
        _responseCount++;
        _events |= FLPROG_HTTP_SERVER_EVENT_RESPONSE;
        return;
    }

    size_t remaining = (size_t)(ctx.responseLength - ctx.responseOffset);
    if (remaining > _writeBudget) remaining = _writeBudget;
    const size_t written = client.write(
        reinterpret_cast<const uint8_t *>(ctx.response + ctx.responseOffset),
        remaining);
    if (written > 0)
    {
        ctx.responseOffset = (uint16_t)(ctx.responseOffset + written);
        ctx.lastActivityAt = millis();

        // On Wi-Fi, request TCP cleanup in the same pass that drains the
        // final HTTP response bytes. FLProgNetworkInterface::pool() updates
        // managed sockets before accepting TCP clients; delaying stop() until
        // the next HTTP pass can leave this slot occupied while a new request
        // is already waiting in the listener backlog.
        const uint8_t transportId = client.transportId();
        const bool wifiTransport =
            transportId == FLPROG_TRANSPORT_WIFI ||
            transportId == FLPROG_TRANSPORT_WIFI_AP;
        const bool responseComplete =
            ctx.responseOffset >= ctx.responseLength &&
            (ctx.responseStructured != 2 || ctx.flash.offset >= ctx.flash.length);
        if (wifiTransport && responseComplete && !ctx.websocketUpgradePending)
        {
            client.stop();
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            _responseCount++;
            _events |= FLPROG_HTTP_SERVER_EVENT_RESPONSE;
            return;
        }
    }
}

bool FLProgNetworkHttpServer::consumeWebSocketByte(
    uint8_t clientId,
    FLProgNetworkTcpServerClient &client,
    ClientContext &ctx,
    uint8_t value)
{
    (void)client;
    ClientContext::WebSocketScratch &ws = ctx.websocket;
    const auto protocolClose = [this, clientId, &client, &ctx](uint16_t code)
    {
        const uint8_t closePayload[2] = {(uint8_t)(code >> 8), (uint8_t)code};
        if (queueWebSocketFrame(ctx, 8, closePayload, sizeof(closePayload)))
        {
            ctx.websocket.phase = WS_STATE_CLOSING;
            ctx.websocket.closeAfterWrite = 1;
        }
        else
        {
            client.stop();
            notifyWebSocketDisconnect(clientId, ctx);
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
        }
    };

    if (ws.headerStep == 0)
    {
        if (value & 0x70U) { protocolClose(1002); return false; }
        ws.fin = (value & 0x80U) != 0;
        ws.frameOpcode = value & 0x0FU;
        if (ws.frameOpcode != 0 && ws.frameOpcode != 1 && ws.frameOpcode != 2 &&
            ws.frameOpcode != 8 && ws.frameOpcode != 9 && ws.frameOpcode != 10)
        {
            protocolClose(1002);
            return false;
        }
        ws.headerStep = 1;
        return true;
    }
    if (ws.headerStep == 1)
    {
        if ((value & 0x80U) == 0) { protocolClose(1002); return false; }
        const uint8_t lengthCode = value & 0x7FU;
        ws.frameLength = 0;
        ws.frameRead = 0;
        if (lengthCode < 126)
        {
            ws.frameLength = lengthCode;
            ws.extLengthBytes = 0;
            ws.headerStep = 3;
        }
        else
        {
            ws.extLengthBytes = lengthCode == 126 ? 2 : 8;
            ws.extLengthRead = 0;
            ws.headerStep = 2;
        }
        return true;
    }
    if (ws.headerStep == 2)
    {
        if (ws.extLengthBytes == 8 && ws.extLengthRead < 6 && value != 0)
        {
            protocolClose(1009);
            return false;
        }
        ws.frameLength = (ws.frameLength << 8) | value;
        ++ws.extLengthRead;
        if (ws.extLengthRead == ws.extLengthBytes)
        {
            if ((ws.extLengthBytes == 2 && ws.frameLength < 126) ||
                (ws.extLengthBytes == 8 && ws.frameLength < 65536UL))
            {
                protocolClose(1002);
                return false;
            }
            ws.headerStep = 3;
        }
        return true;
    }
    if (ws.headerStep == 3)
    {
        ws.mask[ws.maskRead++] = value;
        if (ws.maskRead == 4)
        {
            ws.maskRead = 0;
            const bool control = (ws.frameOpcode & 0x08U) != 0;
            if (control)
            {
                if (!ws.fin || ws.frameLength > 125 ||
                ws.frameLength > sizeof(ws.controlPayload))
                {
                    protocolClose(1002);
                    return false;
                }
            }
            else if (ws.frameOpcode == 1 || ws.frameOpcode == 2)
            {
                if (ws.fragmented || ws.messageLength != 0)
                {
                    protocolClose(1002);
                    return false;
                }
                ws.messageOpcode = ws.frameOpcode;
            }
            else if (!ws.fragmented || ws.messageOpcode == 0)
            {
                protocolClose(1002);
                return false;
            }
            if (!control &&
                ws.frameLength > FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES - ws.messageLength)
            {
                protocolClose(1009);
                return false;
            }
            if (ws.frameLength == 0) return finishWebSocketFrame(clientId, client, ctx);
            ws.headerStep = 4;
        }
        return true;
    }
    if (ws.headerStep == 4)
    {
        const uint8_t decoded = value ^ ws.mask[ws.frameRead & 3U];
        if ((ws.frameOpcode & 0x08U) != 0)
            ws.controlPayload[ws.frameRead] = decoded;
        else
            ctx.body[ws.messageLength + ws.frameRead] = decoded;
        ++ws.frameRead;
        if (ws.frameRead == ws.frameLength)
            return finishWebSocketFrame(clientId, client, ctx);
        return true;
    }
    protocolClose(1002);
    return false;
}

bool FLProgNetworkHttpServer::finishWebSocketFrame(
    uint8_t clientId,
    FLProgNetworkTcpServerClient &client,
    ClientContext &ctx)
{
    ClientContext::WebSocketScratch &ws = ctx.websocket;
    const uint8_t opcode = ws.frameOpcode;
    const uint32_t length = ws.frameLength;
    ws.headerStep = 0;
    ws.frameRead = 0;

    if (opcode == 9)
    {
        (void)queueWebSocketFrame(ctx, 10,
            ws.controlPayload, (uint16_t)length);
        return true;
    }
    if (opcode == 10) return true;
    if (opcode == 8)
    {
        if (length == 1)
        {
            const uint8_t closePayload[2] = {0x03, 0xEA}; // 1002 protocol error
            if (queueWebSocketFrame(ctx, 8, closePayload, sizeof(closePayload)))
            {
                ws.phase = WS_STATE_CLOSING;
                ws.closeAfterWrite = 1;
            }
            else
            {
                client.stop();
                notifyWebSocketDisconnect(clientId, ctx);
                ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            }
            return false;
        }
        if (length >= 2)
        {
            const uint8_t *payload = ws.controlPayload;
            const uint16_t code = (uint16_t)(((uint16_t)payload[0] << 8) | payload[1]);
            if (!wsValidCloseCode(code))
            {
                const uint8_t closePayload[2] = {0x03, 0xEA}; // 1002 invalid status code
                if (queueWebSocketFrame(ctx, 8, closePayload, sizeof(closePayload)))
                {
                    ws.phase = WS_STATE_CLOSING;
                    ws.closeAfterWrite = 1;
                }
                else
                {
                    client.stop();
                    notifyWebSocketDisconnect(clientId, ctx);
                    ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
                }
                return false;
            }
            if (length > 2 && !wsValidUtf8(payload + 2, (uint16_t)(length - 2)))
            {
                const uint8_t closePayload[2] = {0x03, 0xEF}; // 1007 invalid UTF-8 reason
                if (queueWebSocketFrame(ctx, 8, closePayload, sizeof(closePayload)))
                {
                    ws.phase = WS_STATE_CLOSING;
                    ws.closeAfterWrite = 1;
                }
                else
                {
                    client.stop();
                    notifyWebSocketDisconnect(clientId, ctx);
                    ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
                }
                return false;
            }
        }
        if (ws.phase == WS_STATE_CLOSING && ws.closeAfterWrite == 0)
        {
            client.stop();
            notifyWebSocketDisconnect(clientId, ctx);
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            return false;
        }
        if (queueWebSocketFrame(ctx, 8,
                ws.controlPayload, (uint16_t)length))
        {
            ws.phase = WS_STATE_CLOSING;
            ws.closeAfterWrite = 1;
        }
        else
        {
            client.stop();
            notifyWebSocketDisconnect(clientId, ctx);
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
        }
        return false;
    }

    if (length > FLPROG_HTTP_SERVER_WEBSOCKET_MAX_MESSAGE_BYTES - ws.messageLength)
    {
        const uint8_t closePayload[2] = {0x03, 0xF1}; // 1009 message too large
        if (queueWebSocketFrame(ctx, 8, closePayload, sizeof(closePayload)))
        {
            ws.phase = WS_STATE_CLOSING;
            ws.closeAfterWrite = 1;
        }
        return false;
    }
    ws.messageLength = (uint16_t)(ws.messageLength + length);
    if (ws.fin)
    {
        if (ws.phase == WS_STATE_CLOSING)
        {
            ws.messageLength = 0;
            ws.messageOpcode = 0;
            ws.fragmented = 0;
            return true;
        }
        if (ws.messageOpcode == 1 && !wsValidUtf8(ctx.body, ws.messageLength))
        {
            const uint8_t closePayload[2] = {0x03, 0xEF}; // 1007 invalid UTF-8
            if (queueWebSocketFrame(ctx, 8, closePayload, sizeof(closePayload)))
            {
                ws.phase = WS_STATE_CLOSING;
                ws.closeAfterWrite = 1;
            }
            return false;
        }
        if (ws.messageOpcode == 1)
        {
            ctx.body[ws.messageLength] = 0;
            const uint32_t sessionId = ws.sessionId;
            notifyWebSocket(ws.sessionId, FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_TEXT,
                reinterpret_cast<const uint8_t *>(ctx.body), ws.messageLength);
            if (ctx.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET ||
                ctx.websocket.sessionId != sessionId) return false;
        }
        else if (ws.messageOpcode == 2)
        {
            const uint32_t sessionId = ws.sessionId;
            notifyWebSocket(ws.sessionId, FLPROG_HTTP_SERVER_WEBSOCKET_EVENT_BINARY,
                reinterpret_cast<const uint8_t *>(ctx.body), ws.messageLength);
            if (ctx.state != FLPROG_HTTP_SERVER_STATE_WEBSOCKET ||
                ctx.websocket.sessionId != sessionId) return false;
        }
        ws.messageLength = 0;
        ws.messageOpcode = 0;
        ws.fragmented = 0;
    }
    else
    {
        ws.fragmented = 1;
    }
    (void)client;
    return true;
}

void FLProgNetworkHttpServer::processWebSocket(
    uint8_t clientId,
    FLProgNetworkTcpServerClient &client,
    ClientContext &ctx)
{
    // Bound an incomplete incoming frame while allowing ordinary idle WebSockets
    // and bytes already buffered by the transport to keep running.
    if (ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET &&
        ctx.websocket.phase == WS_STATE_CONNECTED &&
        ctx.websocket.headerStep != 0 &&
        _requestTimeoutMs != 0 &&
        (uint32_t)(millis() - ctx.startedAt) >= _requestTimeoutMs &&
        client.available() <= 0)
    {
        _timeoutCount++;
        _events |= FLPROG_HTTP_SERVER_EVENT_TIMEOUT;
        _error = FLPROG_HTTP_SERVER_ERROR_TIMEOUT;
        ctx.error = FLPROG_HTTP_SERVER_ERROR_TIMEOUT;
        client.stop();
        notifyWebSocketDisconnect(clientId, ctx);
        ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
        return;
    }

    if (ctx.responseOffset < ctx.responseLength)
    {
        if (_requestTimeoutMs != 0 &&
            (uint32_t)(millis() - ctx.lastActivityAt) >= _requestTimeoutMs)
        {
            client.stop();
            notifyWebSocketDisconnect(clientId, ctx);
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            return;
        }
        size_t amount = (size_t)(ctx.responseLength - ctx.responseOffset);
        if (amount > _writeBudget) amount = _writeBudget;
        const size_t written = client.write(
            reinterpret_cast<const uint8_t *>(ctx.response + ctx.responseOffset), amount);
        if (written)
        {
            ctx.responseOffset = (uint16_t)(ctx.responseOffset + written);
            ctx.lastActivityAt = millis();
        }
        if (ctx.responseOffset >= ctx.responseLength && ctx.websocket.closeAfterWrite)
        {
            if (ctx.websocket.closeAfterWrite == 2)
            {
                ctx.websocket.closeAfterWrite = 0;
                ctx.startedAt = millis();
                ctx.responseLength = 0;
                ctx.responseOffset = 0;
            }
            else
            {
                client.stop();
                notifyWebSocketDisconnect(clientId, ctx);
                ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            }
        }
        return;
    }
    if (ctx.websocket.phase == WS_STATE_CLOSING)
    {
        if (ctx.websocket.closeAfterWrite == 1)
        {
            client.stop();
            notifyWebSocketDisconnect(clientId, ctx);
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            return;
        }
        if (ctx.websocket.closeAfterWrite == 0 &&
            _requestTimeoutMs != 0 &&
            (uint32_t)(millis() - ctx.startedAt) >= _requestTimeoutMs)
        {
            client.stop();
            notifyWebSocketDisconnect(clientId, ctx);
            ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            return;
        }
    }

    uint16_t work = 0;
    while (work < _readBudget && client.available() > 0 &&
           ctx.state == FLPROG_HTTP_SERVER_STATE_WEBSOCKET &&
           (ctx.websocket.phase == WS_STATE_CONNECTED ||
            (ctx.websocket.phase == WS_STATE_CLOSING && ctx.websocket.closeAfterWrite == 0)))
    {
        const int value = client.read();
        if (value < 0) break;
        ++work;
        ctx.lastActivityAt = millis();
        if (!consumeWebSocketByte(clientId, client, ctx, (uint8_t)value)) break;
        if (ctx.websocket.phase == WS_STATE_CONNECTED &&
            ctx.websocket.headerStep != 0) ctx.startedAt = ctx.lastActivityAt;
        if (ctx.responseOffset < ctx.responseLength) break;
    }
    if (ctx.responseOffset < ctx.responseLength)
    {
        size_t amount = (size_t)(ctx.responseLength - ctx.responseOffset);
        if (amount > _writeBudget) amount = _writeBudget;
        const size_t written = client.write(
            reinterpret_cast<const uint8_t *>(ctx.response + ctx.responseOffset), amount);
        if (written)
        {
            ctx.responseOffset = (uint16_t)(ctx.responseOffset + written);
            ctx.lastActivityAt = millis();
        }
        if (ctx.responseOffset >= ctx.responseLength && ctx.websocket.closeAfterWrite)
        {
            if (ctx.websocket.closeAfterWrite == 2)
            {
                ctx.websocket.closeAfterWrite = 0;
                ctx.startedAt = millis();
                ctx.responseLength = 0;
                ctx.responseOffset = 0;
            }
            else
            {
                client.stop();
                notifyWebSocketDisconnect(clientId, ctx);
                ctx.state = FLPROG_HTTP_SERVER_STATE_CLOSING;
            }
        }
    }
}

bool FLProgNetworkHttpServer::appendResponse(
    ClientContext &ctx,
    const uint8_t *data,
    size_t length)
{
    if (data == nullptr || length == 0) return true;
    if ((size_t)ctx.responseLength + length > FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES)
    {
        ctx.responseOverflow = true;
        return false;
    }
    memcpy(ctx.response + ctx.responseLength, data, length);
    ctx.responseLength = (uint16_t)(ctx.responseLength + length);
    ctx.response[ctx.responseLength] = 0;
    return true;
}

bool FLProgNetworkHttpServer::appendResponseProgmem(
    ClientContext &ctx,
    const char *data,
    size_t length)
{
    if (data == nullptr || length == 0) return true;
    if ((size_t)ctx.responseLength + length > FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES)
    {
        ctx.responseOverflow = true;
        return false;
    }
#if defined(ESP8266)
    for (size_t index = 0; index < length; ++index)
    {
        ctx.response[ctx.responseLength + index] = (char)pgm_read_byte(data + index);
    }
#else
    memcpy(ctx.response + ctx.responseLength, data, length);
#endif
    ctx.responseLength = (uint16_t)(ctx.responseLength + length);
    ctx.response[ctx.responseLength] = 0;
    return true;
}

bool FLProgNetworkHttpServer::buildStructuredResponse(
    ClientContext &ctx,
    int statusCode,
    const char *contentTypeValue,
    const char *bodyValue,
    uint32_t bodyLengthValue,
    bool headerOnly)
{
    if (contentTypeValue == nullptr || contentTypeValue[0] == 0) contentTypeValue = "text/plain";
    if (bodyValue == nullptr) { bodyValue = ""; bodyLengthValue = 0; }

    ctx.responseLength = 0;
    ctx.responseOffset = 0;
    ctx.responseOverflow = false;
    ctx.responseStructured = true;

    char header[320];
    const int headerLength = snprintf(
        header,
        sizeof(header),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n",
        statusCode,
        reasonPhrase(statusCode),
        contentTypeValue,
        (unsigned long)bodyLengthValue);
    if (headerLength <= 0 || (size_t)headerLength >= sizeof(header))
    {
        ctx.responseOverflow = true;
        return false;
    }
    if (!appendResponse(ctx, reinterpret_cast<const uint8_t *>(header), (size_t)headerLength)) return false;
    if (!headerOnly && bodyLengthValue != 0)
    {
        if (!appendResponse(ctx, reinterpret_cast<const uint8_t *>(bodyValue), bodyLengthValue)) return false;
    }
    return true;
}

bool FLProgNetworkHttpServer::buildStructuredResponseProgmem(
    ClientContext &ctx,
    int statusCode,
    const char *contentTypeValue,
    const char *bodyValue,
    uint32_t bodyLengthValue,
    bool headerOnly)
{
    if (contentTypeValue == nullptr || contentTypeValue[0] == 0) contentTypeValue = "text/plain";
    if (bodyValue == nullptr) { bodyValue = ""; bodyLengthValue = 0; }

    ctx.responseLength = 0;
    ctx.responseOffset = 0;
    ctx.responseOverflow = false;
    ctx.responseStructured = true;

    char header[320];
    const int headerLength = snprintf(
        header,
        sizeof(header),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n",
        statusCode,
        reasonPhrase(statusCode),
        contentTypeValue,
        (unsigned long)bodyLengthValue);
    if (headerLength <= 0 || (size_t)headerLength >= sizeof(header))
    {
        ctx.responseOverflow = true;
        return false;
    }
    if (!appendResponse(ctx, reinterpret_cast<const uint8_t *>(header), (size_t)headerLength)) return false;
    if (!headerOnly && bodyLengthValue != 0)
    {
        if (!appendResponseProgmem(ctx, bodyValue, bodyLengthValue)) return false;
    }
    return true;
}

FLProgNetworkHttpServer::ClientContext *FLProgNetworkHttpServer::currentContext()
{
    if (_clients == nullptr || _currentSlot < 0 || _currentSlot >= (int8_t)_clientCapacity) return nullptr;
    return &_clients[(uint8_t)_currentSlot];
}

const FLProgNetworkHttpServer::ClientContext *FLProgNetworkHttpServer::currentContext() const
{
    if (_clients == nullptr || _currentSlot < 0 || _currentSlot >= (int8_t)_clientCapacity) return nullptr;
    return &_clients[(uint8_t)_currentSlot];
}

uint8_t FLProgNetworkHttpServer::method() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? FLPROG_WEB_SERVER_UNKNOWN : ctx->method;
}

const char *FLProgNetworkHttpServer::methodName() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? "" : ctx->methodName;
}

String FLProgNetworkHttpServer::uri() const
{
    const ClientContext *ctx = currentContext();
    return String(ctx == nullptr ? "" : ctx->uri);
}

uint8_t FLProgNetworkHttpServer::methodVersion() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? 0 : ctx->httpMinor;
}

uint8_t FLProgNetworkHttpServer::httpMajor() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? 0 : ctx->httpMajor;
}

uint8_t FLProgNetworkHttpServer::httpMinor() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? 0 : ctx->httpMinor;
}

String FLProgNetworkHttpServer::host() const
{
    const ClientContext *ctx = currentContext();
    return String(ctx == nullptr ? "" : ctx->host);
}

uint16_t FLProgNetworkHttpServer::headersCount() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? 0 : ctx->headerCount;
}

String FLProgNetworkHttpServer::headerKeyAtIndex(uint16_t index) const
{
    const ClientContext *ctx = currentContext();
    if (ctx == nullptr || index >= ctx->headerCount) return String("");
    return String(ctx->headers[index].key);
}

bool FLProgNetworkHttpServer::hasHeaderKey(const String &key) const
{
    return hasHeaderKey(key.c_str());
}

bool FLProgNetworkHttpServer::hasHeaderKey(const char *key) const
{
    const ClientContext *ctx = currentContext();
    if (ctx == nullptr) return false;
    for (uint8_t i = 0; i < ctx->headerCount; ++i)
        if (equalsIgnoreCase(ctx->headers[i].key, key)) return true;
    return false;
}

String FLProgNetworkHttpServer::headerValueAtKey(const String &key) const
{
    return headerValueAtKey(key.c_str());
}

String FLProgNetworkHttpServer::headerValueAtKey(const char *key) const
{
    const ClientContext *ctx = currentContext();
    if (ctx == nullptr) return String("");
    for (uint8_t i = 0; i < ctx->headerCount; ++i)
        if (equalsIgnoreCase(ctx->headers[i].key, key)) return String(ctx->headers[i].value);
    return String("");
}

uint16_t FLProgNetworkHttpServer::argumentsCount() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? 0 : ctx->argumentCount;
}

String FLProgNetworkHttpServer::argumentKeyAtIndex(uint16_t index) const
{
    const ClientContext *ctx = currentContext();
    if (ctx == nullptr || index >= ctx->argumentCount) return String("");
    return String(ctx->arguments[index].key);
}

bool FLProgNetworkHttpServer::hasArgumentKey(const String &key) const
{
    return hasArgumentKey(key.c_str());
}

bool FLProgNetworkHttpServer::hasArgumentKey(const char *key) const
{
    const ClientContext *ctx = currentContext();
    if (ctx == nullptr) return false;
    for (uint8_t i = 0; i < ctx->argumentCount; ++i)
        if (equalsIgnoreCase(ctx->arguments[i].key, key)) return true;
    return false;
}

String FLProgNetworkHttpServer::argumentValueAtKey(const String &key) const
{
    return argumentValueAtKey(key.c_str());
}

String FLProgNetworkHttpServer::argumentValueAtKey(const char *key) const
{
    const ClientContext *ctx = currentContext();
    if (ctx == nullptr) return String("");
    for (uint8_t i = 0; i < ctx->argumentCount; ++i)
        if (equalsIgnoreCase(ctx->arguments[i].key, key)) return String(ctx->arguments[i].value);
    return String("");
}

const uint8_t *FLProgNetworkHttpServer::bodyData() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? nullptr : ctx->body;
}

const char *FLProgNetworkHttpServer::body() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? "" : reinterpret_cast<const char *>(ctx->body);
}

uint32_t FLProgNetworkHttpServer::bodyLength() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? 0 : ctx->bodyReceived;
}

uint32_t FLProgNetworkHttpServer::contentLength() const
{
    const ClientContext *ctx = currentContext();
    return ctx == nullptr ? 0 : ctx->contentLength;
}

String FLProgNetworkHttpServer::contentType() const
{
    const ClientContext *ctx = currentContext();
    return String(ctx == nullptr ? "" : ctx->contentType);
}

bool FLProgNetworkHttpServer::send(
    int statusCode,
    const char *contentTypeValue,
    const char *bodyValue)
{
    ClientContext *ctx = currentContext();
    if (ctx == nullptr) return false;
    const uint32_t length = bodyValue == nullptr ? 0 : (uint32_t)strlen(bodyValue);
    const bool headRequest = ctx->method == FLPROG_WEB_SERVER_HEAD;
    return buildStructuredResponse(*ctx, statusCode, contentTypeValue, bodyValue, length, headRequest);
}

bool FLProgNetworkHttpServer::sendProgmem(
    int statusCode,
    const char *contentTypeValue,
    const char *bodyValue)
{
    ClientContext *ctx = currentContext();
    if (ctx == nullptr) return false;
#if defined(ESP8266)
    const uint32_t length = bodyValue == nullptr ? 0 : (uint32_t)strlen_P(bodyValue);
#else
    const uint32_t length = bodyValue == nullptr ? 0 : (uint32_t)strlen(bodyValue);
#endif
    const bool headRequest = ctx->method == FLPROG_WEB_SERVER_HEAD;
    return buildStructuredResponseProgmem(*ctx, statusCode, contentTypeValue, bodyValue, length, headRequest);
}

bool FLProgNetworkHttpServer::sendStreamProgmem(
    int statusCode, const char *type, const void *data, uint32_t length,
    const char *encoding, bool cacheImmutable)
{
    ClientContext *ctx = currentContext();
    if (!ctx || _legacyAutoStart || (length && !data)) return false;
    if (encoding && strcmp(encoding, "gzip") != 0) return false;
    if (!type || !*type) type = "application/octet-stream";
    ctx->responseLength = ctx->responseOffset = 0;
    ctx->responseOverflow = false;
    ctx->responseStructured = 1;
    const size_t headerCapacity = sizeof(ctx->response) < 320U ? sizeof(ctx->response) : 320U;
    const int count = snprintf(ctx->response, headerCapacity,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\n%sCache-Control: %s\r\nConnection: close\r\n\r\n",
        statusCode, reasonPhrase(statusCode), type, (unsigned long)length,
        encoding ? "Content-Encoding: gzip\r\nVary: Accept-Encoding\r\n" : "",
        cacheImmutable ? "public, max-age=31536000, immutable" : "no-store");
    if (count <= 0 || (size_t)count >= headerCapacity ||
        (size_t)count > FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES) return false;
    ctx->responseLength = (uint16_t)count;
    if (ctx->method != FLPROG_WEB_SERVER_HEAD && length) {
        ctx->flash.data = static_cast<const uint8_t *>(data);
        ctx->flash.length = length; ctx->flash.offset = 0;
        ctx->responseStructured = 2;
    }
    return true;
}

bool FLProgNetworkHttpServer::sendHeaderOnly(
    int statusCode,
    const char *contentTypeValue,
    uint32_t contentLengthValue)
{
    ClientContext *ctx = currentContext();
    if (ctx == nullptr) return false;
    return buildStructuredResponse(*ctx, statusCode, contentTypeValue, "", contentLengthValue, true);
}

void FLProgNetworkHttpServer::sendDefault200Page()
{
    if (_legacyAutoStart && _legacyDirectClient != nullptr)
    {
        print("HTTP/1.1 200 OK\r\n");
        print("Content-Type: text/html\r\n");
        print("Connection: close\r\n\r\n");
        return;
    }
    (void)send(200, "text/html", "");
}

void FLProgNetworkHttpServer::sendDefault404Page()
{
    if (_legacyAutoStart && _legacyDirectClient != nullptr)
    {
        print("HTTP/1.1 404 Not Found\r\n");
        print("Content-Type: text/html\r\n");
        print("Connection: close\r\n\r\n");
        return;
    }
    (void)send(404, "text/html", "");
}

void FLProgNetworkHttpServer::send403Page(String value)
{
    if (_legacyAutoStart && _legacyDirectClient != nullptr)
    {
        print("HTTP/1.1 403 Forbidden\r\n");
        print("Content-Type: text/htm\r\n");
        print("Connection: close\r\n\r\n");
        print(value);
        println();
        return;
    }
    (void)send(403, "text/html", value.c_str());
}

void FLProgNetworkHttpServer::sendJson(String value)
{
    if (_legacyAutoStart && _legacyDirectClient != nullptr)
    {
        print("HTTP/1.1 200 OK\r\n");
        print("Content-Type: text/json\r\n");
        print("Connection: close\r\n\r\n");
        print(value);
        println();
        return;
    }
    (void)send(200, "text/json", value.c_str());
}

size_t FLProgNetworkHttpServer::legacyWriteDirect(
    const uint8_t *data,
    size_t length)
{
    if (_legacyDirectClient == nullptr || data == nullptr || length == 0 || _legacyDirectFailed)
    {
        return 0;
    }

    const size_t maxChunk = 256U;

    // WEB-PORT01 accepted compatibility fix.
    // FLProg 9.x generated page callbacks often start by printing the HTML
    // body directly ("<!DOCTYPE ...") and do not emit an HTTP status line.
    // Historical clients were tolerant of that on port 80, but a proper
    // HTTP/1.1 response must not depend on the selected TCP port.
    //
    // Preserve callbacks which explicitly emit their own response headers
    // (sendDefault200Page(), sendJson(), send403Page(), ...). For a direct
    // legacy response whose FIRST write is not "HTTP/", prepend a minimal
    // 200 response header before streaming the generated page body.
    if (_legacyDirectBytes == 0)
    {
        const bool explicitHttpHeader =
            length >= 5 &&
            data[0] == 'H' &&
            data[1] == 'T' &&
            data[2] == 'T' &&
            data[3] == 'P' &&
            data[4] == '/';

        if (!explicitHttpHeader)
        {
            static const char implicitHeader[] =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: text/html; charset=utf-8\r\n"
                "Connection: close\r\n\r\n";

            const uint8_t *headerData =
                reinterpret_cast<const uint8_t *>(implicitHeader);
            const size_t headerLength = sizeof(implicitHeader) - 1U;
            size_t headerOffset = 0;
            uint32_t headerWaitStarted = millis();

            while (headerOffset < headerLength)
            {
                size_t chunk = headerLength - headerOffset;
                if (chunk > maxChunk) chunk = maxChunk;

                const size_t written =
                    _legacyDirectClient->write(headerData + headerOffset, chunk);
                if (written > 0)
                {
                    headerOffset += written;
                    headerWaitStarted = millis();
                    _legacyDirectResponse = true;
                    _legacyDirectBytes += (uint32_t)written;
                    continue;
                }

                _legacyDirectClient->pool();
                yield();

                if (!_legacyDirectClient->connected() ||
                    (uint32_t)(millis() - headerWaitStarted) >=
                        FLPROG_HTTP_LEGACY_DIRECT_STALL_MS)
                {
                    _legacyDirectFailed = true;
                    _error = FLPROG_HTTP_SERVER_ERROR_TCP_SERVER;
                    return 0;
                }
            }
        }
    }
    size_t offset = 0;
    uint32_t waitStarted = millis();

    while (offset < length)
    {
        size_t chunk = length - offset;
        if (chunk > maxChunk) chunk = maxChunk;

        const size_t written = _legacyDirectClient->write(data + offset, chunk);
        if (written > 0)
        {
            offset += written;
            waitStarted = millis();
            _legacyDirectResponse = true;
            _legacyDirectBytes += (uint32_t)written;
            continue;
        }

        // W5500 can have SEND pending briefly. Poll cooperatively, but never
        // keep the whole FLProg loop blocked for seconds when the browser
        // abandons a refresh. The previous 3-second wait was repeated by many
        // generated print() calls and could stall both HTTP services.
        _legacyDirectClient->pool();
        yield();

        if (!_legacyDirectClient->connected())
        {
            _legacyDirectFailed = true;
            _error = FLPROG_HTTP_SERVER_ERROR_TCP_SERVER;
            break;
        }

        if ((uint32_t)(millis() - waitStarted) >= FLPROG_HTTP_LEGACY_DIRECT_STALL_MS)
        {
            _legacyDirectFailed = true;
            _error = FLPROG_HTTP_SERVER_ERROR_TCP_SERVER;
            break;
        }
    }

    return offset;
}

size_t FLProgNetworkHttpServer::write(const uint8_t *buffer, size_t size)
{
    if (_legacyAutoStart && _legacyDirectClient != nullptr)
    {
        return legacyWriteDirect(buffer, size);
    }

    ClientContext *ctx = currentContext();
    if (ctx == nullptr || buffer == nullptr || size == 0 || ctx->responseStructured == 2) return 0;
    return appendResponse(*ctx, buffer, size) ? size : 0;
}

size_t FLProgNetworkHttpServer::print(const char *value)
{
    if (value == nullptr) return 0;
    return write(reinterpret_cast<const uint8_t *>(value), strlen(value));
}

size_t FLProgNetworkHttpServer::print(int value)
{
    char buffer[24];
    const int count = snprintf(buffer, sizeof(buffer), "%d", value);
    return count > 0 ? print(buffer) : 0;
}

size_t FLProgNetworkHttpServer::print(unsigned int value)
{
    char buffer[24];
    const int count = snprintf(buffer, sizeof(buffer), "%u", value);
    return count > 0 ? print(buffer) : 0;
}

size_t FLProgNetworkHttpServer::print(long value)
{
    char buffer[32];
    const int count = snprintf(buffer, sizeof(buffer), "%ld", value);
    return count > 0 ? print(buffer) : 0;
}

size_t FLProgNetworkHttpServer::print(unsigned long value)
{
    char buffer[32];
    const int count = snprintf(buffer, sizeof(buffer), "%lu", value);
    return count > 0 ? print(buffer) : 0;
}

size_t FLProgNetworkHttpServer::println(const char *value)
{
    const size_t a = print(value);
    const size_t b = print("\r\n");
    return a + b;
}

size_t FLProgNetworkHttpServer::println()
{
    return print("\r\n");
}

bool FLProgNetworkHttpServer::responseQueued() const
{
    const ClientContext *ctx = currentContext();
    return ctx != nullptr && ctx->responseLength != 0;
}

bool FLProgNetworkHttpServer::responseOverflowed() const
{
    const ClientContext *ctx = currentContext();
    return ctx != nullptr && ctx->responseOverflow;
}

void FLProgNetworkHttpServer::resetStatistics()
{
    _requestCount = 0;
    _responseCount = 0;
    _notFoundCount = 0;
    _badRequestCount = 0;
    _timeoutCount = 0;
    _rejectedBodyCount = 0;
    _responseOverflowCount = 0;
}

uint8_t FLProgNetworkHttpServer::getHttpMethodCode(const char *methodValue)
{
    if (methodValue == nullptr) return FLPROG_WEB_SERVER_UNKNOWN;
    if (equalsIgnoreCase(methodValue, "DELETE")) return FLPROG_WEB_SERVER_DELETE;
    if (equalsIgnoreCase(methodValue, "GET")) return FLPROG_WEB_SERVER_GET;
    if (equalsIgnoreCase(methodValue, "HEAD")) return FLPROG_WEB_SERVER_HEAD;
    if (equalsIgnoreCase(methodValue, "POST")) return FLPROG_WEB_SERVER_POST;
    if (equalsIgnoreCase(methodValue, "PUT")) return FLPROG_WEB_SERVER_PUT;
    if (equalsIgnoreCase(methodValue, "CONNECT")) return FLPROG_WEB_SERVER_CONNECT;
    if (equalsIgnoreCase(methodValue, "OPTIONS")) return FLPROG_WEB_SERVER_OPTIONS;
    if (equalsIgnoreCase(methodValue, "TRACE")) return FLPROG_WEB_SERVER_TRACE;
    if (equalsIgnoreCase(methodValue, "COPY")) return FLPROG_WEB_SERVER_COPY;
    if (equalsIgnoreCase(methodValue, "LOCK")) return FLPROG_WEB_SERVER_LOCK;
    if (equalsIgnoreCase(methodValue, "MKCOL")) return FLPROG_WEB_SERVER_MKCOL;
    if (equalsIgnoreCase(methodValue, "MOVE")) return FLPROG_WEB_SERVER_MOVE;
    if (equalsIgnoreCase(methodValue, "PROPFIND")) return FLPROG_WEB_SERVER_PROPFIND;
    if (equalsIgnoreCase(methodValue, "PROPPATCH")) return FLPROG_WEB_SERVER_PROPPATCH;
    if (equalsIgnoreCase(methodValue, "SEARCH")) return FLPROG_WEB_SERVER_SEARCH;
    if (equalsIgnoreCase(methodValue, "UNLOCK")) return FLPROG_WEB_SERVER_UNLOCK;
    if (equalsIgnoreCase(methodValue, "BIND")) return FLPROG_WEB_SERVER_BIND;
    if (equalsIgnoreCase(methodValue, "REBIND")) return FLPROG_WEB_SERVER_REBIND;
    if (equalsIgnoreCase(methodValue, "UNBIND")) return FLPROG_WEB_SERVER_UNBIND;
    if (equalsIgnoreCase(methodValue, "ACL")) return FLPROG_WEB_SERVER_ACL;
    if (equalsIgnoreCase(methodValue, "REPORT")) return FLPROG_WEB_SERVER_REPORT;
    if (equalsIgnoreCase(methodValue, "MKACTIVITY")) return FLPROG_WEB_SERVER_MKACTIVITY;
    if (equalsIgnoreCase(methodValue, "CHECKOUT")) return FLPROG_WEB_SERVER_CHECKOUT;
    if (equalsIgnoreCase(methodValue, "MERGE")) return FLPROG_WEB_SERVER_MERGE;
    if (equalsIgnoreCase(methodValue, "MSEARCH")) return FLPROG_WEB_SERVER_MSEARCH;
    if (equalsIgnoreCase(methodValue, "NOTIFY")) return FLPROG_WEB_SERVER_NOTIFY;
    if (equalsIgnoreCase(methodValue, "SUBSCRIBE")) return FLPROG_WEB_SERVER_SUBSCRIBE;
    if (equalsIgnoreCase(methodValue, "UNSUBSCRIBE")) return FLPROG_WEB_SERVER_UNSUBSCRIBE;
    if (equalsIgnoreCase(methodValue, "PATCH")) return FLPROG_WEB_SERVER_PATCH;
    if (equalsIgnoreCase(methodValue, "PURGE")) return FLPROG_WEB_SERVER_PURGE;
    if (equalsIgnoreCase(methodValue, "MKCALENDAR")) return FLPROG_WEB_SERVER_MKCALENDAR;
    if (equalsIgnoreCase(methodValue, "LINK")) return FLPROG_WEB_SERVER_LINK;
    if (equalsIgnoreCase(methodValue, "UNLINK")) return FLPROG_WEB_SERVER_UNLINK;
    return FLPROG_WEB_SERVER_UNKNOWN;
}

#endif // !FLPROG_NETWORK_AVR_LITE
