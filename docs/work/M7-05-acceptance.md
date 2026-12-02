# M7-05 Примеры Python и приёмка M7

Статус: done (2026-12-03) · Этап: M7 · После: M7-03, M7-04
Jira: [HYD-87](https://decaprox.atlassian.net/browse/HYD-87)

**Цель.** Приёмка этапа: Python работает в `hyd`, редакторе и примерах.

**Читать:**
- `09-roadmap §2` — «Выход» M7
- `07-python-plugins-devices §1.6` — тесты; `08-testing-conformance §5` — карта портирования

**Сделать:**
- `examples/python.hyp` и `libs/lab.py` — `hyd check`, `trace` 3 с без ошибок, загрузка по `serve`; `hyd list-nodes` показывает `py` и библиотеки только при `HY_WITH_PYTHON=ON`.
- Прогон портированных тестов `hy-python/tests` на CPython 3.14 (GIL) и free-threaded (если есть); проверка сборки `-DHY_WITH_PYTHON=OFF`.
- Проверка в редакторе (M5): код `py` правится через инспектор, ошибка узла видна.
- Обновить `STATUS.md`, статусы карточек, `INDEX.md`.

**Готово, когда:**
- Выполнено «Выход» M7 из 09 §2; `make check` зелёный; недоступное (free-threaded сборка и пр.) записано в «Не подтверждено».

**Не делать:** плагины (M8).

**Итог (2026-12-03).** `examples/python.hyp` и `libs/lab.py`: `hyd check` — ok, `serve` поднимает патч; золотые трассы `examples/python`, `help/py`, `help/lab.ema|sine|stats` совпадают с Rust побайтно и добавлены в `passing-cpp.txt` (`hyd.golden` не пропускает `needs-python`, когда собран `hy::python`; всего 102 из 103, расходится только `help/video` — M10). Без Python (`core-only`) узла `py` нет, `lab.*` — ``unknown node type``. `make check` зелёный (117 + 63), TSan (`-L concurrency`, 15 тестов) зелёный. Правка кода `py` так, как её делает инспектор (`SetAttr`): ошибка видна, исправление её снимает — тест `python.node`.

**Не подтверждено:** free-threaded CPython 3.14 (`python3.14t` не используется: тест `SKIP`); проверка руками в GUI редактора (путь `SetAttr` покрыт тестом); aarch64.
