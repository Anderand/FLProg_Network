# Changelog

## dev.29 — 12.12.2026

An incomplete WebSocket frame times out when input stops. The server releases the slot, reports DISCONNECT, and counts the timeout. Quiet connections stay open between frames.

## dev.28 · R2 — 12.12.2026

Verified PhoneWebTest on an ESP32-C3 Mini with a phone. Both examples now wait for page load. PhoneWebTest reports skipped checks and TCP diagnostics. WebSocket_Echo supports manual reconnect. Updated repository URL. The library runtime remains dev.28.

Wi-Fi HTTP responses request connection cleanup on the final write so that a request following a complete response can obtain its slot while a WebSocket is open.

HTTP and WebSocket now distinguish clients reusing the same TCP slot within one millisecond across a skipped poll. Includes a dual-interface test and a [phone test sketch](../examples/PhoneWebTest/PhoneWebTest.ino). [Verification notes](CURRENT_RELEASE_STATUS_EN.md).

This build fixes the HTTP-to-WebSocket transition and disconnect handling, shares route storage, adds bounded WizNet OTA waits, and updates TCP recovery, DHCP timing, SPI validation and SoftAP counters. The optional MQTT broker now resumes retained delivery as acknowledgements arrive. Full AVR builds use smaller broker limits.

[Build results](HISTORY_DEV27_RU.md) · [Notes](HISTORY_DEV27_EN.md)

## EXP-2A-fix4 Interim Changes

- Keeps the closed A3 TransportIdentity/NET NUM/socket lifecycle architecture.
- Adds a Wi-Fi-only compile-time profile.
- Removes W5500/RMII/DHCP wired objects from FLProgNetworkInterface in Wi-Fi-only builds.
- Excludes wired DNS/UDP/socket backend paths from Wi-Fi-only linkage.
- Makes `dhcpMode()` Wi-Fi-only safe without Wiznet DHCP dependencies.
- Makes TCP Client Wi-Fi-only safe without `wiznetHardware()` dependency.
- Removes physical WIZnet/RMII backend fields from TCP/UDP Wi-Fi-only paths.
- Real TCP echo and reconnect tests are hardware-verified.
