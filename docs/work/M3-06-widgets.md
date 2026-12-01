# M3-06 Виджеты как состояние: `button`, `toggle`, `number`, `slider`, `knob`, `textedit`, `menu`, `radio`, `display`, `led`, `gauge`, `bar`, `table`, `logic`, `chart`, `plot`, `xy`, `histogram`, `textlog`

Статус: done · Этап: M3 · После: M3-05
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M3 и вписать ключ)

**Цель.** Узлы `ui.rs` без отрисовки: `ui_state`, `on_ui`, `on_attr`, `persist`.

**Читать:**
- `05-nodes §5` (состояние и ввод виджетов)
- Rust: `crates/hy-nodes-std/src/ui.rs`; тесты `tests/ui.rs`
- `03-engine §9` — `ui_input/ui_state/take_ui_updates`

**Сделать:**
- Все виджеты с форматами состояния из 05 §5 (они уходят клиентам по протоколу M4).
- Порт `tests/ui.rs`; золотые трассы `help/*` виджетов и `examples/panel`.

**Готово, когда:**
- Тесты и золотые трассы зелёные; состояние виджетов совпадает с Rust (по трассам со скриптом `ui`).

**Не делать:** `video` (его делает `hy::cv`, M10).
