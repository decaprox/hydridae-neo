# M5-03 Контроллер `Editor` (без окон)

Статус: done · Этап: M5 · После: M5-02
Jira: HYD-116 (эпик HYD-100)

**Цель.** Единственное место, где меняется состояние редактора (06 §1.1): выделение, вид, run-режим и команды поверх `client::Session`.

**Читать:** `06 §1.1` (команды вместо сигналов), `§6` (жесты — как команды), `§12` (меню).

**Сделать:** `Editor`: `sync` (забыть исчезнувшее, взять `session.select`), выделение (один, переключение, все, резинка, соединение), команды `add_object`, `add_from_palette`, `set_text`, `delete_selection`, `move_selection`, `connect/disconnect`, `undo/redo`, `copy/cut/paste/duplicate`, `encapsulate_selection`, `open/close_subpatch`, `save`, `toggle_run_mode`, `focus_node`, `reset_zoom`, `menu_state`.

**Готово, когда:** `editor_core.editor` зелёный на настоящем `Hub` через loopback (зритель и run-режим ничего не меняют).

**Не делать:** окна, события мыши (`PatchView`), настройки.
