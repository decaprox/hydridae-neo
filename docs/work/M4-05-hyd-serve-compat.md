# M4-05 `hy::client_qt`, `hyd serve` и матрица совместимости с Rust

Статус: done · Этап: M4 · После: M4-04
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M4 и вписать ключ)

**Цель.** C++-`hyd serve` обслуживает Rust-редактор; C++-клиент работает с Rust-`hyd serve`.

**Читать:**
- `04 §11` (перекрёстная совместимость), `03-engine §13`
- Rust: `crates/hyd/src/main.rs` (`serve`)

**Сделать:**
- `hy::client_qt`: `QWebSocket`-транспорт для `hy::client::Transport` (разбор `host:port` → `ws://`, `Hello`, закрытие → `NetClosed`), тест `Session` поверх `hy::server` по сети; фаззер декодера (libFuzzer) на `hy::protocol` — 1 ч без падений.
- `hyd serve [PATCH] --listen --root --token --viewers-control`, `hyd run` + библиотеки; сценарии на `examples/panel.hyp` (правка, виджеты, графики, undo, подпатчи) в обе стороны.

**Готово, когда:**
- Матрица совместимости зелёная; приёмка M4 (`09 §2`), `STATUS.md`.

**Не делать:** Редактор (M5).
