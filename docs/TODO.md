# Not done and not verified

A list, not a plan. Remove what is done; before starting, check in the code that it is not done already.

## Editor

- A half-filled LED while the session reconnects (now it shows "no connection"; `Link` in `shell.hpp`).
- Changing the size of the panel's sheet: protocol v5 has no `PanelSettings`.
- "Graph on parent" and editing an abstraction in an instance's window.

## Engine and server

- `wss://` on the server (`--tls-cert`/`--tls-key`) and announcing the engine in mDNS (X-13).
- A data recording node (X-11) and a node profile `--profile` (X-12).
- Frames through the GStreamer API instead of a subprocess (X-09); one MQTT client per broker (X-10).
- A node `cv.chain`: a chain of operations on one thread.
- Not supported: WASM plugins, VXI-11, streaming sigrok.

## Build and tests

- A clang build and libFuzzer fuzzing of the decoders ([08 §6](internals/08-testing-conformance.md)).
- Building and testing on aarch64 / Raspberry Pi, `cv2` there too.
- Nodes for which [07](internals/07-python-plugins-devices.md) says so (for example `ow18b`) were not tried on real instruments.

## User guide

- The tutorials with hardware are checked without it: the sweep against `examples/guide/sim/scpi_diode.py`, the camera with `@source test`, the ESP32 patch only loads, the heater and the vibration sensor are models. Go through them with a real SCPI instrument, a board and a camera, and add photographs of the wiring.
- The pictures of the boards, `gpio.*`, `ble.scan`, `ow18b`, `midi*` and `mdns.*` in `guide/nodes/` show the patch without the device.
- The site (`make site`) is built locally and published nowhere.
