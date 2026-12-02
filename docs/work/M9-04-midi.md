# M9-04 MIDI: `midiin`, `midiout`, `midiparse`, `midi.ports`

Статус: done (2026-12-03) · Этап: M9 · После: M9-01
Jira: [HYD-91](https://decaprox.atlassian.net/browse/HYD-91)

**Цель.** Ввод и вывод MIDI через RtMidi, кодировщик и парсер как чистые функции.

**Читать:**
- `07-python-plugins-devices §4` — строка `midiin/midiout/midiparse`
- `07-python-plugins-devices §7` — ALSA «Midi Through»
- `01-architecture §5` — зависимость RtMidi (лицензия)
- Rust: `crates/hy-io-midi/src/lib.rs` — порядок и тексты ошибок

**Сделать:**
- Чистые функции `encode_messages` (`note`, `off`, `cc`, `pgm`, `bend`; диапазоны 0–127 / −8192..8191, ошибки как в тестах Rust) и `midiparse` (по видам, realtime — на правые выходы).
- Узлы на RtMidi: колбэк во внешнем потоке → `NodeSender`; порт — подстрока имени (аргумент, `@port`, символ на входе переключает), `midiin` выдаёт сырые байты списком.

**Готово, когда:**
- Юнит-тесты кодировщика/парсера (порт из Rust); тест «Midi Through» (нет — `SKIP`); опция `HY_WITH_MIDI=OFF`.

**Не делать:** BLE-MIDI.
