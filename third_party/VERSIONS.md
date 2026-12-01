# Вендорные библиотеки

Версии закреплены (01-architecture §5). Контрольные суммы всех файлов — в `SHA256SUMS`; проверка: `make third-party-check` (входит в `make check`).

| Библиотека | Версия | Источник | Файлы | Лицензия |
|---|---|---|---|---|
| nlohmann/json | v3.12.0 | https://github.com/nlohmann/json/tree/v3.12.0 | `nlohmann_json/include/nlohmann/json.hpp` (= `single_include/nlohmann/json.hpp`; совпадает с файлом `json.hpp` из архива релиза) | MIT |
| Catch2 | v3.16.1 | https://github.com/catchorg/Catch2/tree/v3.16.1 | `catch2/catch_amalgamated.hpp`, `catch2/catch_amalgamated.cpp` (из `extras/`) | BSL-1.0 |
| toml++ | v3.4.0 | https://github.com/marzer/tomlplusplus/tree/v3.4.0 | `tomlplusplus/toml.hpp` (single header) | MIT |
| pocketfft (C++) | коммит `4d865cba24359b05b37da4e75aee24498c3b78e7`, ветка `cpp` (2026-10-18) | https://github.com/mreineck/pocketfft/tree/4d865cba24359b05b37da4e75aee24498c3b78e7 | `pocketfft/pocketfft_hdronly.h` | BSD-3-Clause |

Тексты лицензий лежат рядом с файлами (`LICENSE*`). Файлы получены 2026-11-30 по `https://raw.githubusercontent.com/<репозиторий>/<тег или коммит>/<путь>` и не менялись.

## Как обновить библиотеку

1. Скачать новые файлы по тегу или коммиту (для `pocketfft` — по полному хэшу коммита, не по имени ветки).
2. Заменить файлы, пересчитать `SHA256SUMS` (`sha256sum <файлы> > SHA256SUMS` из каталога `third_party/`).
3. Обновить таблицу выше (версия, источник, дата).
4. `make check`.

Остальные библиотеки из 01 §5 (RtMidi, pybind11, …) подключаются в карточках своих модулей.
