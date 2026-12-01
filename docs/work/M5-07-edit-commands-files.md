# M5-07 Правка: undo/redo, буфер обмена, дублирование; файлы

Статус: todo · Этап: M5 · После: M5-06
Jira: [HYD-76](https://decaprox.atlassian.net/browse/HYD-76)

**Цель.** Полный цикл правки и сохранения: «создать → соединить → undo → сохранить».

**Читать:**
- `06-editor §6` — `Ctrl+C/X/V/D`, `Ctrl+Z`, `Ctrl+Shift+Z`/`Ctrl+Y`, `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+O`
- `06-editor §2` — диалог файлов (файлы машины движка, `ListFiles`), расширение `.hyp` добавляет сервер
- `06-editor §12` — File и Edit (условия доступности)
- `04-protocol-server §5` — `Copy`, `Paste`, `Undo`, `Redo`, `New`, `Open`, `Save`, `ListFiles`

**Сделать:**
- Команды `Editor`: `undo/redo`, `copy/cut/paste/duplicate` (текст в системном буфере — JSON фрагмента из `Copy`; вставка кладёт левый верхний узел в положение указателя; дублирование — со смещением `[20, 20]`).
- File: New, Open…, Save, Save as…; модальный диалог файлов (каталоги первыми, переход вверх, поле имени).
- Те же методы вызывают меню и горячие клавиши.

**Готово, когда:**
- Тесты: undo/redo через UI, copy/paste/duplicate, Save/Open через диалог на реальном движке в процессе (`Hub` + `LoopbackTransport`), доступность пунктов Edit/File по роли.

**Не делать:** палитру (M5-08), подпатчи (M5-12).
