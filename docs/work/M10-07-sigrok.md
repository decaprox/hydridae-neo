# M10-07 sigrok / DSLogic (`hy::io_sigrok`)

Статус: done (2026-12-03) · Этап: M10 · После: M9-01

**Цель.** Логический анализатор через `sigrok-cli` подпроцессом; `Digital` с аннотациями декодеров.

**Читать:** `07 §5`; `docs/devices/dslogic.md`; `docs/nodes.md` (`sigrok*`); Rust: `crates/hy-io-sigrok`.

**Сделать:** узлы по `nodes.md`, чтение вывода `sigrok-cli` в потоке узла.

**Готово, когда:** тест на драйвере `demo` (нет `sigrok-cli` — `SKIP`).

**Не проверено на железе (2026-12-03):** DSLogic (тест на драйвере `demo`).
