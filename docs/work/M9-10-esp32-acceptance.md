# M9-10 Пример `esp32.hyp`, окно Devices и приёмка M9

Статус: done (2026-12-03) · Этап: M9 · После: M9-02, M9-03, M9-04, M9-05, M9-06, M9-07, M9-08, M9-09
Jira: [HYD-97](https://decaprox.atlassian.net/browse/HYD-97)

**Цель.** Приёмка этапа: устройства на loopback, окно Devices показывает статусы.

**Читать:**
- `09-roadmap §2` — «Выход» M9
- `07-python-plugins-devices §3 п. 6, §7`; `06-editor §10` — окно устройств
- `08-testing-conformance §5` — карта портирования тестов `hy-io-*`

**Сделать:**
- `examples/esp32.hyp` (с ESP32-библиотекой): работает на loopback, `make firmware-test` проходит без изменений.
- Окно Devices (M5-11): все устройства M9 появляются в категориях `device`, `midi`, `osc`, `net`, статус и ошибка видны.
- Проверка: каждое устройство отключается своей опцией `HY_WITH_*`, `hyd list-nodes` соответствует сборке; число `SKIP` в CI-образе равно нулю.
- Обновить `STATUS.md`, статусы карточек, `INDEX.md`; на реальных приборах — «не проверено».

**Готово, когда:**
- Выполнено «Выход» M9 из 09 §2; порт тестов `hy-io-*`; `make check` зелёный.

**Не делать:** BLE, sigrok, камеры (M10).

**Итог (2026-12-03).** `src/io_net/tests/esp32_test.cpp` грузит `examples/esp32.hyp` (без изменений) и играет ESP32 кодом самой прошивки (`firmware/esp32/HydridaeLink/src/OscMessage.cpp`): показания `/sensor-1/adc`, `/sensor-1/volts` доходят до `route`, «ESP32» объявляет `_osc._udp` по mDNS, патч находит его и отправляет `/led 1`. `make firmware-test` проходит без изменений прошивки. `make check` зелёный (`dev` 112 тестов, `core-only` 63 — все `HY_WITH_*=OFF`), `scripts/ci/no_skips.sh dev` — пропусков нет, TSan (`-L concurrency`, 13 тестов) зелёный. Окно Devices берёт узлы по категориям `device`/`midi`/`osc`/`net` — новые узлы в них. Qt-тесты устройств без метки `concurrency`: системный Qt без TSan даёт ложные гонки в `postEvent` (как у `server.qttest`, M0-02).

**Не проверено:** реальные приборы (последовательный порт, SCPI, Modbus RTU, GPIO-линии, MIDI-устройства кроме Midi Through, ESP32-плата); выключение каждой опции `HY_WITH_*` по отдельности (проверено только «все выключены» — `core-only`); aarch64.
