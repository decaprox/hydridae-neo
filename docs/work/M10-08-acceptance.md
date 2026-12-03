# M10-08 Приёмка M10: `make docs`, золотая трасса `help/video`, примеры

Статус: done (2026-12-03) · Этап: M10 · После: M10-03 … M10-07, M6-01

**Цель.** Реестр C++ совпадает с Rust-эталоном: `make docs` не меняет дерево; все золотые трассы проходят.

**Сделать:** `make docs` (полная перегенерация `nodes.md` и `examples/help/`), задание docs-in-sync вместо `docs_subset.py`; `help/video` в `passing-cpp.txt`; `examples/camera.hyp`; `STATUS.md`, карточки, Jira.

**Готово, когда:** «Выход» M10 из 09 §2; `make check` зелёный.

**Результат (2026-12-03).** `make docs` перегенерирует `docs/nodes.md` и `examples/help/` из полного реестра (172 типа); `scripts/ci/docs_in_sync.sh` запускает `make docs` и падает, если дерево изменилось (CTest `hyd.docs` на `docs_subset.py` остаётся — для сборок без модулей). Золотые трассы: 103 из 103 в `dev`; в сборке без `hy::cv` `help/video` пропускается (`SKIP_IDS` в `check.sh`). Примеры (`hyd run --duration 4`): `examples/camera.hyp` — `videotestsrc` 640×480@15, кадры идут через `cv.*` и `video`; `examples/logic.hyp` — драйвер `demo`, 3000 выборок; `examples/multimeter.hyp` — грузится, `ble.scan` сканирует (декодер OW18B проверен на известных пакетах, `io_ble.owon`). `make check` зелёный. **Не проверено:** камеры, OW18B и DSLogic на железе; живой экран редактора с камерой.
