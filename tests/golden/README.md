# Золотые трассы

Ожидаемый вывод `hyd trace` для патчей из `examples/` и `examples/help/`: 103 трассы (6 примеров, 97 help-патчей). Движок должен давать **тот же текст побайтно** ([08 §3](../../docs/internals/08-testing-conformance.md)). Первоначально получены прежней реализацией на Rust.

- `MANIFEST.tsv` — `id`, `patch`, `until_ms`, `script`, `category`, `notes` (через табуляцию, пустое — `-`). `notes`: `ok`, `needs-python`, `no-runtime` или `excluded: причина`.
- `examples/<имя>.trace`, `help/<имя>.trace` — вывод; `help/<имя>.script` — входы.
- `passing-cpp.txt` — какие записи гоняет CTest `hyd.golden`. Убрать запись — значит признать регрессию.
- `check.sh` — сравнение, `generate.py` — генерация.

## Проверить

```bash
ctest --preset dev -R hyd.golden
```

Или напрямую, из корня репозитория: `tests/golden/check.sh` (`HYD` — путь к `hyd`, `SKIP=needs-python` — без Python, `SKIP_IDS=help/video` — без `hy::cv`, `LIST=файл` — только эти записи). Печатает `DIFF <id>` и начало diff.

Одна запись: `hyd trace PATCH --until UNTIL_MS --wall-base 0 --lib libs --lib examples/libs [--script SCRIPT]`.

## Когда менять

Только если поведение изменено осознанно. Обычно достаточно перезаписать разошедшуюся `.trace` командой выше, просмотреть `git diff` и в том же коммите поправить главу. Правка «чтобы прошло» запрещена.

`generate.py` пересоздаёт весь набор и `MANIFEST.tsv` по текущим примерам (каждый патч трижды; невоспроизводимые исключаются). Записи новых узлов нужно добавить в `passing-cpp.txt`; запись `help/chart` в манифесте ведёт на свою копию `help/chart.hyp`, её вернуть вручную.

## Что не покрыто

- Узлы устройств, сети, MIDI, CV и камера: вывод зависит от машины. У них свои тесты с поддельными устройствами ([07 §7](../../docs/internals/07-python-plugins-devices.md)).
- Help-скрипты посылают только `bang` или число, поэтому для узлов с массивами трасса проверяет загрузку, порты и ошибки, но не вычисления: их проверяют тесты модуля.
