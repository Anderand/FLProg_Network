# FLProg_Network dev.29

В этой тестовой версии сервер освобождает место для нового клиента, если приём кадра WebSocket прервался. Паузы между целыми кадрами разрешены.

[Проверка с телефона](docs/PHONE_WEB_TEST_RU.md) для ESP32-C3 и ESP32-S3. Скетч поднимает точку доступа, браузер проверяет HTTP и повторное подключение WebSocket.

[Результаты проверки и установка](docs/CURRENT_RELEASE_STATUS_RU.md) · [Руководство](README_RU.md) · [English](README_EN.md)

[WebSocket](docs/WEBSOCKET_SERVER_RU.md) · [Пример для браузера](examples/WebSocket_Echo/WebSocket_Echo.ino)

## Предыдущие изменения

> r17: [NTP: часовые пояса, сезонный перевод, Basic и Professional](docs/NTP_TIMEZONES_RU.md).

> dev.25: [RP CYW43 Wi-Fi client + SoftAP](docs/RP2040_CYW43_SOFTAP_DEV25_RU.md).

> r16: [MQTT: опрос по периоду, Basic и Professional](docs/MQTT_DYNAMIC_RU.md).
