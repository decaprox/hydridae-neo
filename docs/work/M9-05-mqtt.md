# M9-05 `mqtt.sub`, `mqtt.pub` на libmosquitto

Статус: done (2026-12-03) · Этап: M9 · После: M9-01
Jira: [HYD-92](https://decaprox.atlassian.net/browse/HYD-92)

**Цель.** MQTT-узлы с правильным кодированием полезной нагрузки.

**Читать:**
- `07-python-plugins-devices §4` — строка `mqtt`
- `07-python-plugins-devices §3` п. 5 — пароль из `HYD_MQTT_PASSWORD`
- `07-python-plugins-devices §7` — брокер для теста
- Rust: `crates/hy-io-mqtt` (тесты кодирования)

**Сделать:**
- `mqtt.sub <topic> [@broker host:port] [@qos] [@user]`, `mqtt.pub <topic> [@retain] [@qos] [@broker]`; libmosquitto, `mosquitto_loop_start`, данные через `NodeSender`; маски `+`/`#`.
- Декодирование: валидный JSON → `from_json` (строки → `Symbol`, `5` → `Int`), иначе UTF-8 → `String`, иначе `Bytes`; кодирование по таблице (`Bang` — пусто, `Quantity` — число и т. д.).
- `mqtt.sub`: порядок выдачи — топик (выход 1), затем значение (выход 0); статус на выходе 2 и в `set_status`.

**Готово, когда:**
- Тесты кодека (JSON, текст, байты, `Quantity`), обмен с `mosquitto` из PATH или встроенным мини-брокером (нет — `SKIP`); опция `HY_WITH_MQTT=OFF`.

**Не делать:** TLS (вне объёма, если не сказано в `docs/nodes.md`).
