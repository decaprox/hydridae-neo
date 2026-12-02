# M9-03 `osc.recv`, `osc.send` и кодек OSC

Статус: done (2026-12-03) · Этап: M9 · После: M9-01
Jira: [HYD-90](https://decaprox.atlassian.net/browse/HYD-90)

**Цель.** OSC по UDP, в том числе бандлы и тайм-теги, совместимо с прошивкой ESP32.

**Читать:**
- `07-python-plugins-devices §4` — строка `osc`
- `docs/nodes.md` — порты и описания
- `firmware/esp32/HydridaeLink/src/OscMessage.cpp` — готовая реализация на C++
- Rust: `crates/hy-io-osc` (кодек и тесты)

**Сделать:**
- Кодек OSC (чистая библиотека, без Qt): сообщения и бандлы, типы `i h f d s b T F c N I t [ ]`, обратные отображения `Value` → теги.
- `osc.recv <port> [@bind]` (`QUdpSocket`, выдаёт `List` `[/адрес …]`, тайм-тег будущего момента → `schedule` на логическое время), `osc.send <host> <port>` (резолв один раз; правый вход `host:port` меняет цель).

**Готово, когда:**
- Тесты кодека (все типы, вложенные бандлы, мусорные пакеты), loopback-тест `osc.send` → `osc.recv` на localhost, тайм-тег ставит доставку на логическое время.

**Не делать:** mDNS (M9-07), прошивку (`firmware/esp32/` не меняется).
