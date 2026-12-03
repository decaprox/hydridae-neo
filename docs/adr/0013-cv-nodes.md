# ADR-0013: Набор узлов `cv.*`

- Статус: принято агентом по поручению владельца («решай сам и реализуй», 2026-12-03)
- Дата: 2026-12-03
- Связанные задачи: M10-01 (HYD-26), X-08, X-16, Q-E
- Дополняет: ADR-0007 (камеры), `07 §6.2`

## Контекст

Владелец решил (2026-11-30): OpenCV — обязательная зависимость `hy::cv`; набор `cv.*` покрывает
типовые этапы конвейера (цвет и геометрия, фильтры, морфология, пороги и края, контуры и признаки,
фон и движение, рисование и статистика), порядка 40–60 узлов, задаётся таблицей операций; всё
остальное — узел `py` с `cv2` (M10-02: wheel `opencv-python-headless` ставится под CPython 3.14).
В Rust-версии девять узлов (`cv.gray resize crop threshold blur edges diff stats draw`) со
своими числовыми определениями (`07 §6.2`).

## Решение

### Общее
- Модуль `hy::cv` (`HY_WITH_CV`: OpenCV ≥ 4.6, libturbojpeg, libpng), категория узлов — `cv`.
- Кадр внутри узла — `cv::Mat` поверх буфера `Image` **без копирования** (`Bgr8` → `CV_8UC3`,
  `Gray8` → `CV_8UC1`; прочие форматы приводятся по `07 §6.2`). Результат — новый `Image`
  (`Bgr8` или `Gray8`), метка времени и номер кадра входа сохраняются.
- Каждый узел обрабатывает кадры в **своей рабочей нити**; пока нить занята, новый кадр заменяет
  ожидающий (побеждает новейший; `07 §6.2`). Нечисловые выходы (списки, словари) — тоже из нити.
- Вход не `Image` — ошибка ``expected an image, got T`` (как у `video`).
- **Девять узлов Rust** сохраняют имена, порты, тексты и числовые определения `07 §6.2`
  (допуск ±1 уровень яркости): их реализация — свои циклы или OpenCV с той же арифметикой.
- **Таблица операций** (`src/cv/ops_table.cpp`): строка = имя, синтаксис аргументов, описание,
  входы и выходы, функция `(Mat, Params) → Result`. Узлы и раздел `cv` в `nodes.md` порождаются
  из неё (`hyd docs`). Параметры — аргументы бокса по порядку, атрибуты — `@имя`; правый холодный
  вход, где он есть, заменяет первый параметр.

### Состав (42 узла: 9 из Rust и 33 из таблицы)

| Группа | Узлы (★ — есть в Rust) | OpenCV |
|---|---|---|
| Цвет и геометрия | `cv.gray`★, `cv.resize`★, `cv.crop`★, `cv.convert <bgr\|gray\|hsv\|rgb\|lab>`, `cv.flip [h\|v\|both]`, `cv.rotate <90\|180\|270>`, `cv.inrange <lo…> <hi…> [@space hsv]` (маска), `cv.channel <n>` | `cvtColor`, `resize`, ROI, `flip`, `rotate`, `inRange`, `extractChannel` |
| Фильтры | `cv.blur`★, `cv.gaussian [ksize=5] [@sigma 0]`, `cv.median [ksize=5]`, `cv.bilateral [d=9] [@sigma_color 75] [@sigma_space 75]`, `cv.sharpen [amount=1]`, `cv.equalize`, `cv.clahe [clip=2] [@tile 8]` | `GaussianBlur`, `medianBlur`, `bilateralFilter`, unsharp mask, `equalizeHist`, `CLAHE` |
| Морфология | `cv.morph <erode\|dilate\|open\|close\|gradient\|tophat\|blackhat> [k=3] [@shape rect\|ellipse\|cross] [@iter 1]`, `cv.erode [k=3]`, `cv.dilate [k=3]` | `morphologyEx`, `erode`, `dilate` |
| Пороги и края | `cv.threshold`★, `cv.otsu [@invert]`, `cv.adaptive [block=11] [c=2] [@method mean\|gaussian] [@invert]`, `cv.edges`★, `cv.canny [lo=50] [hi=150]`, `cv.sobel [@dx 1] [@dy 0] [@ksize 3]`, `cv.laplacian [@ksize 3]` | `threshold(OTSU)`, `adaptiveThreshold`, `Canny`, `Sobel`, `Laplacian` |
| Контуры и признаки | `cv.contours [@min_area 50] [@max 100]` → список `{x y w h area cx cy}`, `cv.circles [@min_r 5] [@max_r 0] [@dist 20]` → `{x y r}`, `cv.lines [@threshold 50] [@min_len 30] [@gap 10]` → `[x1 y1 x2 y2]`, `cv.corners [@max 50] [@quality 0.01] [@dist 10]` → `[x y]`, `cv.match` (правый вход — шаблон) → `{x y score}`, `cv.qr` → текст | `findContours`, `HoughCircles`, `HoughLinesP`, `goodFeaturesToTrack`, `matchTemplate`, `QRCodeDetector` |
| Фон и движение | `cv.diff`★, `cv.bgsub [@history 500] [@threshold 16]` → маска и доля, `cv.flow` → средний вектор `[dx dy]` | `absdiff`, `createBackgroundSubtractorMOG2`, `calcOpticalFlowFarneback` |
| Рисование и статистика | `cv.draw`★, `cv.stats`★, `cv.text <текст> [@x 10] [@y 30] [@color white] [@scale 1]`, `cv.histogram [@bins 32]` → список по каналам, `cv.coverage` → доля ненулевых | `rectangle`, `putText`, `calcHist`, `countNonZero` |
| Сочетание кадров | `cv.mask` (правый вход — маска), `cv.blend [alpha=0.5]` (правый вход — второй кадр), `cv.absdiff` (правый вход) | `copyTo(mask)`, `addWeighted`, `absdiff` |

Плюс в модуле `hy::cv`, вне таблицы: `camera`, `image.save`, `image.record`, виджет `video` — по
`docs/nodes.md` и `07 §6.1, §6.3`.

### Граница с `py`
Всё, что не укладывается в «кадр → кадр/числа» одной функцией с параметрами, — `py` с `cv2`:
каскады и DNN-детекторы, калибровка камеры, трекеры с состоянием сложнее фона, гомографии по точкам,
произвольные ядра. Узел `py` получает кадр `ndarray` BGR без копирования (H-705, M7).

### `cv.chain`
**Позже.** Каждый узел — своя нить, кадры не копируются (`Image` — `shared_ptr`), так что цепочка
узлов стоит в основном переключений потоков; `cv.chain` вводится, если замер на Pi покажет, что их
доля заметна.

## Отвергнутые альтернативы
- **Только девять узлов Rust + `py`** — нарушает решение владельца (40–60 узлов) и заставляет ставить
  `cv2` ради типовых шагов.
- **Узел на каждую функцию OpenCV** — сотни узлов без пользы; редкое — через `py`.
- **Отдельные узлы `cv.open/close/...`** — свёрнуты в `cv.morph <op>` (и два самых частых — отдельно).

## Последствия
- `+` Типовые конвейеры (порог → морфология → контуры → рисование) собираются без Python.
- `+` Таблица даёт единообразные порты, тексты ошибок и документацию.
- `−` Расширенные узлы не имеют оракула: их проверяют тесты на синтетических кадрах.
