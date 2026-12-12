# FLProg_Network 1.0.0-rc.6a.dev.28

12 December 2026 · API level 10006 · R2 examples and verification

The HTTP server checks a TCP slot generation counter alongside its acceptance timestamp. This prevents a new connection from inheriting an old HTTP or WebSocket session if the slot was reused in the same millisecond across a skipped HTTP poll.

On Wi-Fi STA and SoftAP, the server requests cleanup after the final bytes of an ordinary HTTP response are accepted. This avoids dropping the next request while a WebSocket occupies the other slot. Streaming, partial writes, W5500 and HTTP 101 upgrades retain their separate completion conditions.

PhoneWebTest R2 was verified on an ESP32-C3 Mini with a phone. Both example pages now wait for the browser load event before connecting. The test records skipped checks even if HTTP succeeds after a failed WebSocket connection. The library runtime is unchanged from dev.28.

The [phone test](../examples/PhoneWebTest/PhoneWebTest.ino) starts an isolated Wi-Fi access point. Join FLProg-Test-28 with password Flprog28Check and open [the local test page](http://192.168.4.1/) in one tab. This is a bench test with public credentials. The screen shows latency and free heap. A complete pass displays 9/9.

See the [test report](CURRENT_RELEASE_STATUS_RU.md) for measured firmware sizes and hardware coverage. [Previous dev.27 measurements](HISTORY_DEV27_RU.md) apply to that earlier release.
