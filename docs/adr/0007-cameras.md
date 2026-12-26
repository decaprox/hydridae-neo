# ADR-0007: Cameras and image processing

- Status: accepted
- Date: 2026-11-28
- Related questions: Q13, Q15

## Context

USB cameras (UVC), Pi Camera and IP cameras (RTSP) are needed, showing video in the client over the network and processing
frames. The system has GStreamer (the runtime: `v4l2src`, `rtspsrc`, `videotestsrc`, `jpegenc`…) but no
GStreamer headers and no OpenCV (neither for Rust nor `cv2` for Python).

## Decision

### Capture: GStreamer as a subprocess
- The `camera` node runs `gst-launch-1.0` with the pipeline
  `<source> ! videorate drop-only=true ! videoconvert ! videoscale ! video/x-raw,format=BGR,width=W,height=H,framerate=F/1 ! fdsink`
  and reads exactly `W·H·3` bytes per frame from stdout. The source by `@source`:
  `test` (`videotestsrc`), `/dev/videoN` (`v4l2src`), `rtsp://…` (`rtspsrc latency=0 ! decodebin`),
  `libcamera` (`libcamerasrc`, Pi Camera — the usual V4L2 way does not work with libcamera), or one's own
  `@pipeline`. The same approach as with sigrok (ADR-0006): no FFI, no headers, all sources alike.
- Frames do not accumulate: the reading thread keeps only the last frame and wakes the node if it has not
  taken the previous one yet. Slow processing = skipped frames, not a growing delay.
- The process is restarted 2 s after it exits (an RTSP break, a USB reconnection).

### Display: JPEG over the network
- The widget node `video` encodes the last frame into a JPEG (the crate `image`) in its own worker thread and
  gives it to the client as the widget's state (≤ 30 Hz, ADR-0001). While the encoder is busy frames
  are skipped. The size for display is limited by `@width` (640 by default), the quality is `@quality`.
- In the client the video is drawn as a texture; the mouse selects an ROI, which goes back to the patch in pixels
  of the original frame (`[x y w h]`).

### Processing
- The basic operations are in pure Rust (`cv.gray`, `cv.resize`, `cv.crop`, `cv.threshold`, `cv.blur`,
  `cv.edges`, `cv.diff`, `cv.stats`, `cv.draw`): enough for the usual tasks of a laboratory (brightness in
  an area, motion, a threshold on an LED, frames).
- Everything else is Python nodes with `cv2`/numpy: a frame comes as an `ndarray` H×W×3 (BGR, as in OpenCV),
  an `ndarray` uint8 goes back as a frame. One copy each way for now (≈0.1 ms at 640×480);
  passing without copying (the buffer protocol) is postponed until large frames are needed.
- `cv2` is not a dependency: `pip install opencv-python-headless` if wanted.

### Recording
- `image.save <path>` is a snapshot (JPEG/PNG by the extension), `image.record <directory> @every s` a time lapse
  of numbered JPEGs. Recording a video file — through GStreamer, later.

## Consequences
- `+` One mechanism for all cameras, tests without a camera (`videotestsrc`), no system
  `-dev` packages for the build.
- `−` A runtime dependency on `gst-launch-1.0`; the needed plugins (v4l2, rtsp, libav, libcamera)
  are installed separately.
- `−` Processing in Rust is simple; complex vision goes through Python and `cv2`.
- Highlighting (overlays) is drawn into the frame by the node `cv.draw`, not over the video in the client.
