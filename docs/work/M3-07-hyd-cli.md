# M3-07 `hyd`: `check`, `fmt`, `libs`, `list-nodes`

Статус: done · Этап: M3 · После: M3-06
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M3 и вписать ключ)

**Цель.** Остальные команды CLI, кроме `serve` (M4) и `docs` (M3-08).

**Читать:**
- `03-engine §13` (CLI), `§12` (`hyd libs`)
- Rust: `crates/hyd/src/main.rs`, `libs.rs`; тесты `crates/hyd/tests`

**Сделать:**
- `check` (проблемы построчно, код 1), `fmt [--check]` (каноническая запись, `rewritten`/`not canonical`), `libs`, `list-nodes [--category]`; коды выхода 0/1/2 и тексты — как в Rust.
- Поток `hyd run` с `--lib`/`HYDRIDAE_LIB_PATH`, горячая перезагрузка библиотек раз в секунду (`Libraries::changed`).

**Готово, когда:**
- Тесты CLI (запуск бинаря на примерах) зелёные; `hyd fmt --check` на всём `examples/` даёт «canonical».

**Не делать:** `docs` (M3-08), `serve` (M4).
