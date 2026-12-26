# ADR-0013: The set of nodes `cv.*`

- Status: accepted
- Date: 2026-12-03
- Related tasks: M10-01 (HYD-26), X-08, X-16, Q-E
- Extends: ADR-0007 (cameras), `07 §6.2`

## Context

OpenCV is a mandatory dependency of `hy::cv`; the set `cv.*` covers
the usual stages of a pipeline (colour and geometry, filters, morphology, thresholds and edges, contours and features,
background and motion, drawing and statistics), about 40–60 nodes, and is given by a table of operations; everything
else is a `py` node with `cv2` (M10-02: the wheel `opencv-python-headless` installs under CPython 3.14).
The Rust version had nine nodes (`cv.gray resize crop threshold blur edges diff stats draw`) with
numeric definitions of their own (`07 §6.2`).

## Decision

### Common
- The module `hy::cv` (`HY_WITH_CV`: OpenCV ≥ 4.6, libturbojpeg, libpng), the node category is `cv`.
- Inside a node a frame is a `cv::Mat` over the buffer of `Image` **without copying** (`Bgr8` → `CV_8UC3`,
  `Gray8` → `CV_8UC1`; other formats are converted by `07 §6.2`). The result is a new `Image`
  (`Bgr8` or `Gray8`), the timestamp and frame number of the input are kept.
- Every node processes frames in **a worker thread of its own**; while the thread is busy a new frame replaces
  the waiting one (the newest wins; `07 §6.2`). Outputs that are not frames (lists, dictionaries) come from the thread too.
- An input that is not an `Image` is the error ``expected an image, got T`` (as for `video`).
- **The nine nodes of Rust** keep the names, ports, texts and numeric definitions of `07 §6.2`
  (a tolerance of ±1 brightness level): they are implemented by our own loops or by OpenCV with the same arithmetic.
- **The table of operations** (`src/cv/ops_table.cpp`): a row = name, syntax of arguments, description,
  inlets and outlets, a function `(Mat, Params) → Result`. The nodes and the section `cv` of `nodes.md` are generated
  from it (`hyd docs`). Parameters are the box arguments in order, attributes are `@name`; the right cold
  inlet, where there is one, replaces the first parameter.

### Contents (42 nodes: 9 from Rust and 33 from the table)

| Group | Nodes (★ — were in Rust) | OpenCV |
|---|---|---|
| Colour and geometry | `cv.gray`★, `cv.resize`★, `cv.crop`★, `cv.convert <bgr\|gray\|hsv\|rgb\|lab>`, `cv.flip [h\|v\|both]`, `cv.rotate <90\|180\|270>`, `cv.inrange <lo…> <hi…> [@space hsv]` (a mask), `cv.channel <n>` | `cvtColor`, `resize`, ROI, `flip`, `rotate`, `inRange`, `extractChannel` |
| Filters | `cv.blur`★, `cv.gaussian [ksize=5] [@sigma 0]`, `cv.median [ksize=5]`, `cv.bilateral [d=9] [@sigma_color 75] [@sigma_space 75]`, `cv.sharpen [amount=1]`, `cv.equalize`, `cv.clahe [clip=2] [@tile 8]` | `GaussianBlur`, `medianBlur`, `bilateralFilter`, unsharp mask, `equalizeHist`, `CLAHE` |
| Morphology | `cv.morph <erode\|dilate\|open\|close\|gradient\|tophat\|blackhat> [k=3] [@shape rect\|ellipse\|cross] [@iter 1]`, `cv.erode [k=3]`, `cv.dilate [k=3]` | `morphologyEx`, `erode`, `dilate` |
| Thresholds and edges | `cv.threshold`★, `cv.otsu [@invert]`, `cv.adaptive [block=11] [c=2] [@method mean\|gaussian] [@invert]`, `cv.edges`★, `cv.canny [lo=50] [hi=150]`, `cv.sobel [@dx 1] [@dy 0] [@ksize 3]`, `cv.laplacian [@ksize 3]` | `threshold(OTSU)`, `adaptiveThreshold`, `Canny`, `Sobel`, `Laplacian` |
| Contours and features | `cv.contours [@min_area 50] [@max 100]` → a list of `{x y w h area cx cy}`, `cv.circles [@min_r 5] [@max_r 0] [@dist 20]` → `{x y r}`, `cv.lines [@threshold 50] [@min_len 30] [@gap 10]` → `[x1 y1 x2 y2]`, `cv.corners [@max 50] [@quality 0.01] [@dist 10]` → `[x y]`, `cv.match` (the right inlet is the template) → `{x y score}`, `cv.qr` → text | `findContours`, `HoughCircles`, `HoughLinesP`, `goodFeaturesToTrack`, `matchTemplate`, `QRCodeDetector` |
| Background and motion | `cv.diff`★, `cv.bgsub [@history 500] [@threshold 16]` → a mask and a share, `cv.flow` → the mean vector `[dx dy]` | `absdiff`, `createBackgroundSubtractorMOG2`, `calcOpticalFlowFarneback` |
| Drawing and statistics | `cv.draw`★, `cv.stats`★, `cv.text <text> [@x 10] [@y 30] [@color white] [@scale 1]`, `cv.histogram [@bins 32]` → a list per channel, `cv.coverage` → the share of non-zero pixels | `rectangle`, `putText`, `calcHist`, `countNonZero` |
| Combining frames | `cv.mask` (the right inlet is the mask), `cv.blend [alpha=0.5]` (the right inlet is the second frame), `cv.absdiff` (the right inlet) | `copyTo(mask)`, `addWeighted`, `absdiff` |

The module `hy::cv` also has, outside the table, `camera`, `image.save`, `image.record` and the widget `video` — by
`docs/nodes.md` and `07 §6.1, §6.3`.

### The boundary with `py`
Everything that does not fit "frame → frame/numbers" by one function with parameters is `py` with `cv2`:
cascades and DNN detectors, camera calibration, trackers with a state more complex than the background, homographies from points,
arbitrary kernels. A `py` node gets the frame as a BGR `ndarray` without copying (H-705, M7).

### `cv.chain`
**Later.** Every node is a thread of its own, frames are not copied (`Image` is a `shared_ptr`), so a chain
of nodes costs mostly thread switches; `cv.chain` will be introduced if a measurement on a Pi shows that their
share is noticeable.

## Rejected alternatives
- **Only the nine nodes of Rust + `py`** makes one install `cv2` for ordinary steps.
- **A node for every OpenCV function** is hundreds of nodes without use; what is rare goes through `py`.
- **Separate nodes `cv.open/close/...`** are folded into `cv.morph <op>` (and the two most frequent are separate).

## Consequences
- `+` Ordinary pipelines (threshold → morphology → contours → drawing) are assembled without Python.
- `+` The table gives uniform ports, error texts and documentation.
- `−` The extended nodes have no oracle: they are checked by tests on synthetic frames.
