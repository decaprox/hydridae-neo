# M10-04 `hy::cv`: кадры, девять узлов Rust, `camera`, `image.save/record`

Статус: done (2026-12-03) · Этап: M10 · После: M10-01

**Цель.** Базовая обработка изображений и камера работают как в Rust (допуск ±1 уровень яркости).

**Читать:** `07 §6.1, §6.2`; `adr/0007-cameras.md`, `adr/0013-cv-nodes.md`; `docs/nodes.md` (`camera`, `cv.*`, `image.*`); Rust: `crates/hy-cv/src/{frame,ops,camera}.rs`, `tests/camera.rs`.

**Сделать:** модуль `hy::cv` (`HY_WITH_CV`): `Frame`/приведение форматов, рабочая нить узла (побеждает новейший кадр); `cv.gray resize crop threshold blur edges diff stats draw` по определениям 07 §6.2; `camera` (`gst-launch-1.0` подпроцессом, только `videotestsrc` в тестах); `image.save`/`image.record` (libjpeg-turbo, libpng).

**Готово, когда:** тесты на синтетических кадрах и порт `tests/camera.rs` (нет `gst-launch-1.0` — `SKIP`); тексты совпадают с `nodes.md`.
