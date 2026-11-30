# M0-01 Каркас репозитория

Статус: todo · Этап: M0 · После: —
Jira: [HYD-4](https://decaprox.atlassian.net/browse/HYD-4)

**Цель.** Корень репозитория `hydridae-neo` с системой сборки, пресетами и стилем: все следующие карточки начинаются с зелёной сборки.

**Читать** (строки — в `docs/INDEX.md`):
- `01-architecture §3` — раскладка каталогов, таблица целей CMake, опции `HY_QT` и `HY_WITH_*`
- `01-architecture §7` — пресеты, флаги предупреждений, `make check`, `make docs`
- `01-architecture §8` — `clang-format` / `clang-tidy`, именование
- `01-architecture §5` — сторонние библиотеки для `third_party/`
- `09-roadmap §1` п. 2 и §5 Q-F — размещение: новый репозиторий, только C++, без каталога `cpp/`

**Сделать:**
- Перенести из прежнего (Rust) репозитория в корень: `docs/` (с `qt-rewrite/golden/`, `vectors/`, `adr/`, `work/`, `tools/`), `python/hydridae/`, `libs/`, `examples/`. История коммитов не переносится; ссылки `rust:` в спецификации указывают на прежний репозиторий, коммит `485399e`. Судьбу `firmware/` решить здесь и записать в `STATUS.md`.
- `CMakeLists.txt`, `CMakePresets.json` в корне, пресеты из 01 §7 (`dev`, `tsan`, `release`, `rpi`, `core-only`, `coverage`).
- `Makefile`-обёртка: `check` (форматирование → сборка `dev` → `ctest` → `core-only`) и `docs`.
- `.clang-format` (LLVM, 100 колонок, отступ 2) и `.clang-tidy` по 01 §8.
- `third_party/` с закреплёнными версиями/хэшами (nlohmann/json, Catch2, pocketfft — по 01 §5).
- Опции `HY_QT` и `HY_WITH_*`; значения по умолчанию — по 01 §3.
- Проверить, что `python3 -I tools/gen_index.py --check` и `golden/check.sh` работают на новом месте; поправить пути, если нет.

**Готово, когда:**
- `cmake --preset dev && cmake --build --preset dev && ctest --preset dev` зелёные на пустых целях.
- `cmake --preset core-only` конфигурируется (`-DHY_QT=OFF`).
- Флаги `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror` включены (вендорный код — `SYSTEM`).

**Не делать:** код модулей (только пустые цели) и CI — это M0-02, M0-03.
