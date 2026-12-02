# M7-04 Библиотеки `.py`, hot reload, NumPy без копирования

Статус: done (2026-12-03) · Этап: M7 · После: M7-02
Jira: [HYD-86](https://decaprox.atlassian.net/browse/HYD-86)

**Цель.** Узлы-библиотеки (`lab.ema`, `lab.sine`, `lab.stats`) работают и перечитываются на лету; массивы идут в NumPy без копирования.

**Читать:**
- `07-python-plugins-devices §1.3` — библиотеки узлов (`--lib`, один уровень подкаталогов, `hylib_<stem>`, `_hy_meta`), hot reload
- `07-python-plugins-devices §1.4` — `Array`/`Image` ⇄ `ndarray`; абзац про `py::capsule`, `writeable = False` (H-705)
- `03-engine §8, §12` — живые правки (`recreate_nodes`), библиотеки
- Rust: `crates/hy-python/src/conv.rs`

**Сделать:**
- `_load_library(path, module_name)`: каталоги `--lib` и один уровень вложенности, файлы на `_` пропускаются, тип `<stem>.<name>`, категория из `_hy_meta` (по умолчанию `python`), политика из мета.
- Hot reload: опрос mtime раз в секунду, пересоздание узлов (`recreate_nodes`), ошибка загрузки — в журнал, прежние типы остаются.
- Конверсии `Array`/`Image`: `py::array(dtype, shape, strides, ptr, base)` с `capsule` на копию `shared_ptr`, `writeable = False`; обратно — копирование один раз («кража» для C-непрерывного владеющего массива); без NumPy — списки.

**Готово, когда:**
- Тесты: `lab.ema`, `lab.sine`, `lab.stats`, hot reload (правка файла → новое поведение), ошибка загрузки оставляет старые типы, нулевое копирование проверяется сравнением адресов буфера, `numpy` недоступен.

**Не делать:** `@async` (M7-03).
