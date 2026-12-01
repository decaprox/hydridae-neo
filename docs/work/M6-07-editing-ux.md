# M6-07 Редактирование: порты, подсказки, заметка, падение

Статус: done · Этап: M6 · После: M6-06
Jira: — (заводится по просьбе)

**Сделать (по просьбе владельца, 2026-12-01):** исправлено падение (segfault) при вводе в бокс: `QLineEdit` удалял сам себя внутри `returnPressed` (use-after-free в Qt, санитайзеры его не видят) — теперь `deleteLater` в боксе, редакторе числа и инспекторе; область захвата портов (`port_hit_*`), провод от входа к выходу (`Drag::from_inlet`), курсор над портом, `QToolTip` по портам и узлам (`port_tooltip`); бокс: сигнатура узла, список имён и `@`-атрибутов (`box_hint`, `doc_attributes`), `↑/↓/Tab/Enter/Esc`; `NoteEditor` — WYSIWYG-редактор заметки (Markdown ⇄ `QTextEdit`); X-19 в 09 §3.

**Готово, когда:** `editor_core.{geometry,canvas,palette_menu}`, `editor_widgets.{view,window,app}` зелёные (в `app` — настоящий WebSocket и разные тексты в боксе).

**Не делать:** `video` (M10).
