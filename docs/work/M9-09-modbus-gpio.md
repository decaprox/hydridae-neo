# M9-09 `modbus` и `gpio`

Статус: done (2026-12-03) · Этап: M9 · После: M9-01
Jira: [HYD-96](https://decaprox.atlassian.net/browse/HYD-96)

**Цель.** Modbus (TCP/RTU) и GPIO через libmodbus и libgpiod ≥ 2.

**Читать:**
- `07-python-plugins-devices §4` — строки `modbus`, `gpio`
- `07-python-plugins-devices §7` — поддельный Modbus-сервер, перечисление линий
- Rust: `crates/hy-io-modbus/tests/fake.rs`, `crates/hy-io-gpio`

**Сделать:**
- `modbus <tcp:host[:port] | rtu:/dev/ttyUSB0[:baud]> [unit=1] [@timeout]`: libmodbus в потоке узла, запрос-ответ последовательно; `read holding|input|coils|discrete`, `write`, `coil`; слова `u32/i32/f32` — старшее слово первым; выход — результат и метка запроса.
- `gpio.in`, `gpio.out`, `gpio.lines` на libgpiod ≥ 2.0 (потоки событий, `@bias`, `@debounce`); на ПК проверяется только перечисление линий.

**Готово, когда:**
- Тесты Modbus на поддельном TCP-сервере (все функции, порядок слов, таймаут), `gpio.lines` при наличии `/dev/gpiochip*` (иначе `SKIP`); обе опции `HY_WITH_MODBUS/GPIO=OFF` собираются.

**Не делать:** реальные GPIO и RTU-устройства (отметить «не проверено на железе»).

**Не проверено на железе (2026-12-03):** RTU-устройства Modbus; `gpio.in`/`gpio.out` на реальных линиях (тест только перечисляет линии `/dev/gpiochip0`).
