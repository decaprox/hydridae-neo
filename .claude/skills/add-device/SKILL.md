---
name: add-device
description: Add hardware or network support to Hydridae — a new I2C or UART sensor for the ESP32/Black Pill/Pico 2 firmware, a new board, or a new device module (src/io_*) for an instrument or protocol. Use when a request names a sensor, chip, instrument, bus or protocol.
---

# Add a device

First see whether an existing node already does it: `serial` (any framing), `scpi` (TCP and USBTMC instruments), `modbus`, `osc.*`, `mqtt.*`, `http.request`, `ws.client`, `sigrok.capture`. A small protocol over one of them is an abstraction (`libs/*.hyp`) or a Python node (`libs/*.py`), with no C++ at all.

Always read `docs/internals/07-python-plugins-devices.md` §3 (the rules for device nodes) by its lines in `docs/INDEX.md`.

## A. A sensor on a board (I2C or UART)

The node's ports follow from tables, so a sensor is mostly a row and a reader. Models: `bmp180` for I2C, `mhz19b` for UART. `grep -rn -i bmp180 src/esp32 src/io_esp32 src/editor_widgets firmware/esp32/hyserial` (or `mhz19`) shows every place.

1. `src/esp32/config.cpp`: the addresses, fields and units, and the row in `all_sensors` (I2C) or `all_uart_sensors` (UART; mind the size of the array). Options of its own (as `range`, `abc` of mhz19b) also need `config.hpp`, parsing, writing and checking there.
2. `firmware/esp32/hyserial/hylink.h`: I2C — `SensorKind`, `sensor_init`, `sensor_read` (returns the number of values, 0 for a failed reading, −1 for "not ready yet"). Never wait in the loop for a long conversion: use `phase` and `started_us`. UART — a step function like `mhz19_step`. Drivers are our own, without external libraries.
3. `src/esp32/firmware.cpp`: `sensor_kind` maps the type to the enumeration (its last line is a fallback: do not rely on it).
4. The designer takes I2C sensors from the table. Options of its own need fields in `src/editor_widgets/firmware_designer.cpp`.
5. Tests in `src/esp32/tests/esp32_test.cpp`: the channels, the generated project, and the conversion arithmetic against the datasheet's example (`hylink.h` compiles on the host).
6. If PlatformIO is installed, build the generated project for each board. Say plainly what was not tried on hardware.

Anything that changes the frames of `wire.hpp` must raise the board protocol's version, and old boards will ask to be flashed.

A new board is a table in `src/esp32/board.cpp`, a branch in `hylink.h`, a node type in `src/io_esp32/nodes.cpp` and a drawing in the designer; read 07 §4.2 on `pico2` first.

## B. A module for an instrument or protocol

Model without Qt: `src/io_modbus/` (a library on a thread of the node). Model with Qt on the IO thread: `src/io_scpi/`, `src/io_serial/`.

1. `src/io_<x>/`: `CMakeLists.txt` (`hy_add_module`, `hy_add_test`, an early `return()` without `HY_ENABLE_<X>`), `include/hy/io_<x>/nodes.hpp` with `register_nodes(Registry &)`, the source, `tests/`.
2. Connect it: `hy_feature(<X> …)` in `cmake/HyFeatures.cmake`; the lists in `src/CMakeLists.txt` (`HY_MODULES`, and `HY_QT_MODULES` if it links Qt); the `foreach` in `src/hyd/CMakeLists.txt`; the three places in `src/hyd/devices.cpp`; `HY_WITH_<X>` `OFF` in the `core-only` preset; the package in `scripts/ci/install-deps.sh`; the tables in 01 §3 and §5. Check the library's license: GPL is not allowed (run such a program as a subprocess instead, as `sigrok` does).
3. The node: never block a handler. Work happens in an `IoTask` or `std::jthread`, results come through `ctx.sender()` → `on_async`; stop the thread in `on_stop`. Report `ctx.set_status`, reconnect by itself (`hy/engine/devices.hpp`), take passwords only from the environment.
4. Keep parsing and encoding as pure functions and test them directly. Test the node against a fake device in the test (a TCP server, a `socat` pty), never against real hardware; a missing program is `HY_SKIP`. See 07 §7.

## Finish

```bash
cmake --preset dev && cmake --build --preset dev 2>&1 | tail -20
ctest --preset dev -R 'esp32|firmware|io_<x>|hyd' 2>&1 | tail -20
make docs
```

Write the page of the node for the user guide (text, example, picture: skill `add-node`, §4). Describe it in 07 §4 (add "Not tried on hardware" when that is so) and add a line to `docs/internals/09-changes.md`. Then `make docs-index`, `make fmt`, `make check`, and `ctest --preset tsan` when there are threads.
