# FLProg_Network 1.0.0-rc.6a.dev.27

12 December 2026 · API level 10006

Development build. See the [verification report](HISTORY_DEV27_RU.md) for the exact targets, memory figures and remaining hardware checks. The [earlier dev.17 report](HISTORY_DEV17_PR28_EN.md) describes an older build.

Replace the whole `FLProg_Network` folder under `ideV8/portable/sketchbook/libraries`. Keep the previous version outside the Arduino library search path. Restart the IDE and rebuild the project. Confirm the selected path and version in verbose build output.

The WebSocket example uses one HTTP port and one explicit WebSocket endpoint. Existing web widgets keep using HTTP. Check registration and startup results. Use global build flags consistently across the sketch and library sources when changing capacities.

The optional MQTT broker uses clean sessions. Slow subscribers may lose live messages if the acknowledgement window is full. Check `liveDeliveryDrops()`. A reconnect while all physical client slots are occupied may require a retry.

Board builds and host simulations do not establish hardware behaviour. No firmware was uploaded during this verification.
