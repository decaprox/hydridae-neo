# M5-07 Инспектор

Статус: done · Этап: M5 · После: M5-06
Jira: HYD-120 (эпик HYD-100)

**Цель.** Dock «Inspector» (06 §9): узел, соединение, документ.

**Сделать:** `editor_core::inspector_model` (`parse_value`, `has_code`, `code_text/value`, `watched_outlets`, `reorder_index`) и `InspectorView`: тип и текст бокса (`SetText` по Enter), ошибка и статус, **Inlets** (тип, горячесть, поле «send» → `SendValue`), **Outlets** (живые значения через `want_values`), код `py`/`formula`/`expr` (Apply → `SetAttr code`, Revert), соединение (earlier/later → `Reorder`, Delete), документ (путь, число узлов и соединений, памятка жестов); описание типа из `NodeDoc`. Окно опрашивает инспектор и подписывается на выходы выбранного узла.

**Готово, когда:** `editor_core.inspector` и три сценария в `editor_widgets.window` (текст/send/живое значение; код формулы меняет выходы; порядок fan-out) зелёные.

**Не делать:** подсветка Python (`QSyntaxHighlighter`) — отдельной карточкой, «on panel» — с панелью (M6).
