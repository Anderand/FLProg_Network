'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { performance } = require('node:perf_hooks');

const root = path.resolve(__dirname, '..');
const phoneSketchPath = path.join(root, 'examples', 'PhoneWebTest', 'PhoneWebTest.ino');
const echoSketchPath = path.join(root, 'examples', 'WebSocket_Echo', 'WebSocket_Echo.ino');
const networkHeaderPath = path.join(root, 'src', 'flprogNetwork.h');
const httpHeaderPath = path.join(root, 'src', 'service', 'flprogNetworkHttpServer.h');

function readPage(sketchPath, chunkCount) {
  const sketch = fs.readFileSync(sketchPath, 'utf8');
  const chunks = [...sketch.matchAll(/R"HTML\(([\s\S]*?)\)HTML"/g)].map((match) => match[1]);
  assert.equal(chunks.length, chunkCount, `${path.basename(sketchPath)} PAGE chunk count`);
  return { sketch, chunks };
}

const versionHeader = fs.readFileSync(networkHeaderPath, 'utf8');
const version = versionHeader.match(/^#define FLPROG_NETWORK_VERSION_STRING\s+"([^"]+)"/m)?.[1];
assert.ok(version, 'library version macro exists');
const phone = readPage(phoneSketchPath, 2);
const phoneHtml = phone.chunks[0] + version + phone.chunks[1];
const phoneScript = phoneHtml.match(/<script>\s*([\s\S]*?)<\/script>/)?.[1];
assert.ok(phoneScript, 'PhoneWebTest inline script exists');
const echo = readPage(echoSketchPath, 1);
const echoHtml = echo.chunks[0];
const echoScript = echoHtml.match(/<script>\s*([\s\S]*?)<\/script>/)?.[1];
assert.ok(echoScript, 'WebSocket_Echo inline script exists');

const delay = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
async function waitFor(predicate, message, timeoutMs = 2500) {
  const until = Date.now() + timeoutMs;
  while (Date.now() < until) {
    if (predicate()) return;
    await delay(1);
  }
  throw new Error(`Timed out waiting for ${message}`);
}

function makeEventTarget(target) {
  target._listeners = new Map();
  target.addEventListener = function (type, callback, options = {}) {
    const entries = this._listeners.get(type) || [];
    entries.push({ callback, once: Boolean(options.once) });
    this._listeners.set(type, entries);
  };
  target.dispatch = function (type, event = {}) {
    this[`on${type}`]?.(event);
    const remaining = [];
    for (const entry of this._listeners.get(type) || []) {
      entry.callback(event);
      if (!entry.once) remaining.push(entry);
    }
    this._listeners.set(type, remaining);
  };
  return target;
}

async function simulatePhone({ outcomes, holdFirstStatus = false }) {
  const elements = Object.fromEntries(['out', 'again', 'state', 'v'].map((id) => [id, {
    textContent: '', disabled: id === 'again', onclick: null,
  }]));
  const sockets = [];
  const statusesWithOpenWs = [];
  let fetchCount = 0;
  let fetchSuccessCount = 0;
  let gateRelease;
  let gateUsed = false;
  let loadListener;
  let loadCalls = 0;

  class FakeWebSocket {
    static CONNECTING = 0;
    static OPEN = 1;
    constructor(url) {
      assert.equal(url, 'ws://192.168.4.1/ws');
      this.readyState = FakeWebSocket.CONNECTING;
      this.onopen = null; this.onerror = null; this.onmessage = null; this.onclose = null;
      makeEventTarget(this);
      const outcome = outcomes.shift() || 'open';
      sockets.push(this);
      queueMicrotask(() => {
        if (outcome === 'fail') {
          this.readyState = 3;
          this.dispatch('error', new Error('simulated handshake failure'));
        } else {
          this.readyState = FakeWebSocket.OPEN;
          this.dispatch('open');
        }
      });
    }
    send(data) {
      assert.equal(this.readyState, FakeWebSocket.OPEN);
      queueMicrotask(() => this.dispatch('message', { data }));
    }
    close() {
      if (this.readyState >= 2) return;
      this.readyState = 2;
      setTimeout(() => { this.readyState = 3; this.dispatch('close'); }, 2);
    }
  }

  const fetch = async (_url, options) => {
    fetchCount++;
    statusesWithOpenWs.push(sockets.some((socket) => socket.readyState === FakeWebSocket.OPEN));
    assert.ok(options.signal);
    if (holdFirstStatus && !gateUsed) {
      gateUsed = true;
      await new Promise((resolve) => { gateRelease = resolve; });
    } else await delay(1);
    fetchSuccessCount++;
    return {
      ok: true,
      json: async () => ({
        version, ap: true, ip: '192.168.4.1', heap: 189000,
        clients: 2, listen: true, begin: true, routes: [true, true, true],
        tcpAccept: 7, tcpReject: 0, wsAccepted: 2, badRequest: 0,
        httpErr: 0, requests: 12, favicon: 1,
      }),
    };
  };
  const window = {
    firstWs: null,
    addEventListener(type, callback, options = {}) {
      if (type === 'load') loadListener = { callback, once: Boolean(options.once) };
    },
    dispatchLoad() {
      loadCalls++;
      const current = loadListener;
      current?.callback({ type: 'load' });
      if (current?.once) loadListener = null;
    },
  };
  const context = {
    window,
    document: { getElementById: (id) => elements[id] },
    location: { host: '192.168.4.1' },
    performance, WebSocket: FakeWebSocket, fetch, Date, AbortController,
    Promise, Error, setTimeout, clearTimeout,
  };
  vm.createContext(context);
  new vm.Script(phoneScript, { filename: 'PhoneWebTest.inline.js' }).runInContext(context);

  assert.equal(sockets.length, 0, 'WebSocket waits for window.load');
  assert.equal(fetchCount, 0, 'HTTP test waits for window.load');
  assert.equal(typeof loadListener?.callback, 'function', 'load event is registered');
  window.dispatchLoad();
  if (holdFirstStatus) {
    await waitFor(() => fetchCount === 1, 'first held status request');
    elements.again.onclick();
    elements.again.onclick();
    assert.equal(fetchCount, 1, 'clicks while run is busy do not start another run');
    window.dispatchLoad();
    await delay(2);
    assert.equal(sockets.length, 1, 'load listener does not start a duplicate run');
    gateRelease?.();
  }
  await waitFor(() => elements.state.textContent.startsWith('РЕЗУЛЬТАТ:'), 'phone test result');
  const log = elements.out.textContent;
  const result = elements.state.textContent;
  const resultLines = log.split('\n').filter((line) => /^[✓✗·]/u.test(line));
  const summary = log.match(/Итог: (\d+)\/9 · ошибок (\d+) · пропусков (\d+)/)?.slice(1).map(Number);
  return {
    log, result, resultLines, summary, sockets, fetchCount, fetchSuccessCount,
    statusesWithOpenWs, loadCalls, buttonEnabled: !elements.again.disabled,
  };
}

test('PhoneWebTest starts once on window.load and completes nine checks on success', async () => {
  const state = await simulatePhone({ outcomes: ['open', 'open'], holdFirstStatus: true });
  assert.equal(state.loadCalls, 2, 'load is dispatched twice to test the once guard');
  assert.equal(state.fetchCount, 5);
  assert.equal(state.fetchSuccessCount, 5);
  assert.equal(state.resultLines.length, 9);
  assert.deepEqual(state.summary, [9, 0, 0]);
  assert.equal(state.result, 'РЕЗУЛЬТАТ: УСПЕХ');
  assert.equal(state.sockets.length, 2, 'one initial WS and one retry WS only');
  assert.ok(state.statusesWithOpenWs.every(Boolean), 'all HTTP status checks run with the first WS open');
  assert.equal(state.buttonEnabled, true, 'repeat button is re-enabled after completion');
});

test('PhoneWebTest reports first WS failure, five HTTP-only skips, and a successful retry honestly', async () => {
  const state = await simulatePhone({ outcomes: ['fail', 'open'] });
  assert.equal(state.fetchCount, 5);
  assert.equal(state.fetchSuccessCount, 5);
  assert.equal(state.resultLines.length, 9);
  assert.deepEqual(state.summary, [1, 1, 7]);
  assert.equal(state.result, 'РЕЗУЛЬТАТ: ЕСТЬ ОШИБКИ');
  assert.match(state.log, /✗ Первый WS не открыт/);
  assert.match(state.log, /✓ Повторный WS, эхо и закрытие/);
  assert.equal(state.resultLines.filter((line) => line.includes('HTTP /status')).length, 5);
  assert.equal(state.resultLines.filter((line) => line.startsWith('·') && line.includes('HTTP /status')).length, 5,
    'successful HTTP responses without an open WS are skips, not co-operation passes');
  assert.ok(state.statusesWithOpenWs.every((isOpen) => !isOpen));
  assert.doesNotMatch(state.log, /undefined/);
  assert.match(state.log, /TCP 7\/0 принято\/отказано; WS 2; badRequest 0; httpErr 0; запросы 12; favicon 1/);
});

test('WebSocket_Echo reconnect button waits for open and sends text only on an open socket', async () => {
  const elements = Object.fromEntries(['status', 'log', 'send', 'reconnect', 'message'].map((id) => [id, {
    textContent: id === 'message' ? 'Hello from browser' : '',
    disabled: ['send', 'reconnect'].includes(id), onclick: null,
  }]));
  const sockets = [];
  class FakeWebSocket {
    static CONNECTING = 0;
    static OPEN = 1;
    constructor(url) {
      assert.equal(url, 'ws://panel.local/ws');
      this.readyState = 0;
      this.onopen = null; this.onclose = null; this.onerror = null; this.onmessage = null;
      sockets.push(this);
    }
    send(data) {
      assert.equal(this.readyState, FakeWebSocket.OPEN);
      this.sent.push(data);
    }
    sent = [];
    open() { this.readyState = 1; this.onopen?.(); }
    close() { this.readyState = 3; this.onclose?.(); }
    receive(data) { this.onmessage?.({ data }); }
  }
  let loadListener;
  let loadCalls = 0;
  const window = {
    addEventListener(type, callback, options = {}) {
      if (type === 'load') loadListener = { callback, once: Boolean(options.once) };
    },
    dispatchLoad() {
      loadCalls++;
      const current = loadListener;
      current?.callback({ type: 'load' });
      if (current?.once) loadListener = null;
    },
  };
  const context = {
    window,
    document: { getElementById: (id) => elements[id] },
    location: { host: 'panel.local' },
    WebSocket: FakeWebSocket,
  };
  vm.createContext(context);
  new vm.Script(echoScript, { filename: 'WebSocket_Echo.inline.js' }).runInContext(context);
  assert.equal(sockets.length, 0, 'echo example also waits for window.load');
  window.dispatchLoad();
  await waitFor(() => sockets.length === 1, 'echo WebSocket creation');
  window.dispatchLoad();
  assert.equal(sockets.length, 1, 'repeated load does not open a duplicate WebSocket');
  const first = sockets[0];
  elements.message.value = 'before-open';
  elements.send.onclick();
  assert.deepEqual(first.sent, [], 'send is ignored while CONNECTING');
  assert.equal(elements.send.disabled, true);
  first.open();
  assert.equal(elements.status.textContent, 'Connected');
  assert.equal(elements.send.disabled, false);
  assert.equal(elements.reconnect.disabled, true);
  elements.message.value = 'hello echo';
  elements.send.onclick();
  assert.deepEqual(first.sent, ['hello echo']);
  first.receive('hello echo');
  assert.match(elements.log.textContent, /Echo: hello echo/);
  first.close();
  assert.equal(elements.status.textContent, 'Disconnected');
  assert.equal(elements.send.disabled, true);
  assert.equal(elements.reconnect.disabled, false);
  elements.reconnect.onclick();
  assert.equal(sockets.length, 2, 'reconnect button creates a fresh socket after close');
  elements.reconnect.onclick();
  assert.equal(sockets.length, 2, 'a repeated reconnect click does not duplicate CONNECTING socket');
  const second = sockets[1];
  second.open();
  elements.message.value = 'after reconnect';
  elements.send.onclick();
  assert.deepEqual(second.sent, ['after reconnect']);
  assert.equal(loadCalls, 2);
});

test('WebSocket_Echo page fits the ordinary buffered HTTP response', () => {
  const httpHeader = fs.readFileSync(httpHeaderPath, 'utf8');
  const maxResponse = Number(httpHeader.match(/#define FLPROG_HTTP_SERVER_MAX_RESPONSE_BYTES\s+(\d+)U/)?.[1]);
  assert.ok(maxResponse > 0, 'HTTP response buffer size is defined');
  const pageBytes = Buffer.byteLength(echoHtml, 'utf8');
  const headers = `HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: ${pageBytes}\r\nConnection: close\r\n\r\n`;
  const fullResponseBytes = Buffer.byteLength(headers, 'ascii') + pageBytes;
  assert.match(echo.sketch, /http->send\(200,\s*"text\/html; charset=utf-8",\s*PAGE\)/);
  assert.doesNotMatch(echo.sketch, /sendStreamProgmem\(/);
  assert.ok(pageBytes <= maxResponse - 224,
    `PAGE body ${pageBytes} B must reserve at least 224 B for headers within ${maxResponse} B`);
  assert.ok(fullResponseBytes <= maxResponse,
    `complete ordinary response is ${fullResponseBytes} B; buffer is ${maxResponse} B`);
});
