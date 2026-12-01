# M6-04 Окно фронт-панели

Статус: done · Этап: M6 · После: M6-03
Jira: HYD-126 (эпик HYD-23)

**Сделать:** `editor_core::PanelCanvas` (виджеты на панели в `margin + pos`, управление как в run-режиме, Arrange — перетаскивание и ресайз за угол через `SetPanel` (≥ 10×10), put on / remove, новый виджет сразу на панель, редактор числа) и `editor_widgets::PanelWindow`/`PanelView` (отдельное окно, список виджетов патча, Present: `F11`/`Esc`); `View → Panel window`, `hy-editor --panel/--present`. Исправлено: жест toggle при неизвестном состоянии включает.

**Готово, когда:** `editor_core.panel` (5) и сценарий окна панели в `editor_widgets.window` зелёные.

**Не делать:** `video` (M10), иконки палитры (M6-05).
