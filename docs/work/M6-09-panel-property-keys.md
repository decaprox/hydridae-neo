# M6-09 Свойство «on panel», Ctrl+E для панели, вставка message

Статус: done · Этап: M6 · После: M6-08
Jira: — (заводится по просьбе)

**Сделать (по просьбе владельца, 2026-12-01):** флажок «on panel» у виджета в инспекторе; панель блокируется и разблокируется `Ctrl+E` (`PanelWindow::toggle_arrange`), в Arrange — сетка, пунктирные рамки, подпись режима, контекстное меню (New widget ▸, Remove from panel); в списке видов панели `message` и `scope`; клавиши как в Max `M`/`B`/`T`/`C`/`I`/`F`/`S`/`D`/`L` (`Key::M…`, `BoxEdit::initial`) и пункты Edit; значки bang и toggle повторяют виджеты; X-21 в 09 §3.

**Готово, когда:** `editor_widgets.window` (on panel, M/B/T/C, Ctrl+E) и остальные зелёные.

**Не делать:** `video` (M10).
