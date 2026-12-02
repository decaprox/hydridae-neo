# M7-01 `hy::python`: интерпретатор, встроенный SDK, контракт функций

Статус: done (2026-12-03) · Этап: M7 · После: M3-08
Jira: [HYD-83](https://decaprox.atlassian.net/browse/HYD-83)

**Цель.** Интерпретатор CPython создаётся лениво и один раз; SDK `hydridae` загружается из бинарника; C++ вызывает функции контракта.

**Читать:**
- `07-python-plugins-devices §1.1` — встраивание, GIL, не финализировать интерпретатор
- `07-python-plugins-devices §1.2` — контракт «движок ⇄ SDK» (`_create_inline`, `_create_class`, `_invoke`, `_load_library`, `_format_exception`, `_install_stdout`)
- `01-architecture §2` — порядок остановки (T6: воркер останавливается до интерпретатора)
- `01-architecture §5` — сторонние библиотеки (CPython, pybind11 ≥ 3.0)

**Сделать:**
- Модуль `src/python`, цель `HY_WITH_PYTHON`: `hy::python::init()` (идемпотентно, потокобезопасно), `Py_Finalize` не вызывается; доступ только под `py::gil_scoped_acquire`.
- CMake встраивает `python/hydridae/__init__.py` строкой (`file(READ)` → генерируемый `.cpp`); при старте SDK исполняется как модуль `hydridae` и кладётся в `sys.modules`; вызывается `_install_stdout()`; `numpy` импортируется, если есть.
- Тонкие C++-обёртки над функциями контракта; SDK не менять (D1: тот же файл, что в Rust).
- Сборка с `-DHY_WITH_PYTHON=OFF` проходит.

**Готово, когда:**
- Тест: `init()` дважды из двух потоков, `print` внутри вызова уходит в журнал движка, `_format_exception` отдаёт полный traceback, SDK импортируется без `numpy`.

**Не делать:** узел `py` (M7-02), конверсии значений (M7-02).
