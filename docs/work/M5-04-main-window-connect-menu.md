# M5-04 Главное окно, экран подключения, меню

Статус: todo · Этап: M5 · После: M5-03
Jira: [HYD-73](https://decaprox.atlassian.net/browse/HYD-73)

**Цель.** Запускается `hy-editor`, подключается к движку и показывает пустой патч в окне с меню и док-панелями.

**Читать:**
- `06-editor §2` — окна, командная строка `hy-editor [ADDR] [--panel] [--present] [--token T]`
- `06-editor §3` — экран подключения, недавние адреса, обрыв соединения
- `06-editor §12` — `MenuModel::items(menu, state)`, меню File/Edit/View/Help
- `06-editor §1.1` — таймер опроса 16 мс, `Tick` 100 мс

**Сделать:**
- Исполняемый `hy-editor`: `MainWindow` (`QMenuBar`, центральный `PatchView`, `QDockWidget` Palette/Inspector/Console — пока пустые), сохранение раскладки (`saveState`) и «Reset layout», строка статуса, кнопка `Take lock`.
- `ConnectView`: адрес, имя, токен (пароль), «want edit», недавние адреса, Connect/Cancel, строка ошибки; обрыв возвращает на экран подключения.
- `MenuModel` и привязка к `QAction` (включено/отмечено — только отсюда); окно «Keyboard shortcuts» и About — в M5-11.
- Ключи `--panel`/`--present` принимаются, окно панели — M6.

**Готово, когда:**
- Тест `losing_the_connection_returns_to_the_connect_screen`; тесты `MenuModel` (доступность пунктов по роли и состоянию); `hy-editor` подключается к C++-`hyd serve` и показывает `examples/hello.hyp`.

**Не делать:** жесты и команды правки (M5-05…M5-07), содержимое док-панелей (M5-08, M5-09, M5-11).
