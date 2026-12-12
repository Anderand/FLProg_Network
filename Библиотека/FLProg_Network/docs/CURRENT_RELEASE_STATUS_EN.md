# FLProg_Network 1.0.0-rc.6a.dev.29

12 December 2026 · test build · API level 10006

A client that stopped sending midway through a WebSocket frame could keep the only WebSocket slot occupied indefinitely. The server now releases the slot after the interval set by `setRequestTimeout()`. The default is 5 seconds from the last byte read. Zero disables the timeout. Buffered data takes priority over expiration. Outgoing traffic does not reset the receive timer.

The application receives a single `DISCONNECT` event and `timeoutCount()` increases by one. A quiet connection can stay open between frames, including fragments of a message. The change applies after the WebSocket handshake.

This version was tested on a Windows TCP loopback setup and compiled for ESP32-C3. The [Russian report](CURRENT_RELEASE_STATUS_RU.md) includes the results. The earlier hardware test with a phone used dev.28 R2.

---

# Historical results for dev.28 R2

# FLProg_Network 1.0.0-rc.6a.dev.28

12 December 2026 · API level 10006 · R2 examples and verification

The HTTP server checks a TCP slot generation counter alongside its acceptance timestamp. This prevents a new connection from inheriting an old HTTP or WebSocket session if the slot was reused in the same millisecond across a skipped HTTP poll.

On Wi-Fi STA and SoftAP, the server requests cleanup after the final bytes of an ordinary HTTP response are accepted. This avoids dropping the next request while a WebSocket occupies the other slot. Streaming, partial writes, W5500 and HTTP 101 upgrades retain their separate completion conditions.

PhoneWebTest R2 was verified on an ESP32-C3 Mini with a phone. Both example pages now wait for the browser load event before connecting. The test records skipped checks even if HTTP succeeds after a failed WebSocket connection. The library runtime is unchanged from dev.28.

The [phone test](../examples/PhoneWebTest/PhoneWebTest.ino) starts an isolated Wi-Fi access point. Join FLProg-Test-28 with password Flprog28Check and open [the local test page](http://192.168.4.1/) in one tab. This is a bench test with public credentials. The screen shows latency and free heap. A complete pass displays 9/9.

See the [test report](CURRENT_RELEASE_STATUS_RU.md) for measured firmware sizes and hardware coverage. [Previous dev.27 measurements](HISTORY_DEV27_RU.md) apply to that earlier release.
