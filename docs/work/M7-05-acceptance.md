# M7-05 Примеры Python и приёмка M7

Статус: todo · Этап: M7 · После: M7-03, M7-04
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
