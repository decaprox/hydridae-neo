# M5-08 Окно устройств, диалог файлов движка, снимки окон

Статус: done · Этап: M5 · После: M5-07
Jira: HYD-121 (эпик HYD-100)

**Цель.** Остальные окна M5 (06 §2, §10) и проверка отрисовки.

**Сделать:** `editor_core::devices` (`device_rows` — узлы категорий `device/midi/osc/net`; `parent_dir`, `join_path`); `DevicesWindow` (таблица узел/статус/ошибка, «No device or protocol nodes in this patch.»); `FileDialog` — файлы **машины движка** через `ListFiles` (каталоги первыми, `..`, поле имени для «Save as»), модальный `MainWindow::ask_path` для Open/Save as; View → Devices window; тест `every_window_renders` (`HY_SCREENSHOTS=<каталог>` оставляет PNG).

**Готово, когда:** `editor_core.devices` и `editor_widgets.window` (окно устройств, диалог файлов на настоящем `Hub` с каталогом, `every_window_renders`) зелёные.

**Не делать:** подсветка Python, окно панели (M6), справка со списком версий.
