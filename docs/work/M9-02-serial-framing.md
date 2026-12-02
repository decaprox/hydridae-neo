# M9-02 `serial`, `serial.ports` и фрейминг SLIP/COBS

Статус: done (2026-12-03) · Этап: M9 · После: M9-01
Jira: [HYD-89](https://decaprox.atlassian.net/browse/HYD-89)

**Цель.** Последовательный порт с четырьмя видами фрейминга.

**Читать:**
- `07-python-plugins-devices §4` — строка `serial`
- `docs/nodes.md` — синтаксис, порты, описания (нормативно)
- `07-python-plugins-devices §7` — `socat` PTY
- Rust: `crates/hy-io-serial/src/framing.rs` (вместе с тестами)

**Сделать:**
- `framing.hpp`: чистая библиотека — `line`, `raw`, SLIP (RFC 1055), COBS (`cobs_encode/decode`); портируются тесты Rust.
- Узел `serial <path> [baud] [@framing …] [@eol …]` на `QSerialPort` в IO-потоке, `serial.ports` на `QSerialPortInfo`; вход текст/`Bytes`/список байтов; выход `String` или `Bytes`, статус `open/closed/error`, повторное открытие через 2 с; неизвестный framing — ошибка создания.

**Готово, когда:**
- Тесты фрейминга (таблицы кадров, обрезанные и склеенные пакеты); тест на паре PTY от `socat` (нет `socat` — `SKIP`); опция `HY_WITH_SERIAL=OFF` собирается.

**Не делать:** реальные порты машины (07 §3 п. 4).
