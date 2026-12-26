# ESP32

Two firmwares:

- **`hyserial/hylink.h`** is the runtime of the nodes `esp32`, `esp32s3`, `blackpill` and `pico2` (an ESP32 on
  a USB serial port; an ESP32-S3 on its own USB or UART0; a Black Pill STM32F411 on its own
  USB, the branch `ARDUINO_ARCH_STM32`; a Pico 2 RP2350 on its own USB, the branch `ARDUINO_ARCH_RP2040`). The firmware
  is generated and flashed by the engine itself from the designer in the editor (a middle click on the node); the file
  is embedded into the engine at build time. The protocol is in `src/esp32/include/hy/esp32/wire.hpp`,
  the description in `docs/internals/07-python-plugins-devices.md` §4.2. There is no need to add it by hand.
- **`HydridaeLink/`** is an Arduino library for a board on Wi-Fi (OSC over UDP), below.

# ESP32: HydridaeLink

An Arduino library for ESP32: the board exchanges OSC messages with the Hydridae engine over UDP and
finds it through mDNS.

- The board announces itself as `<name>._osc._udp.local` (TXT `role=device`).
- It finds the engine by `_hydridae._udp` (in the patch: `mdns.advertise _hydridae._udp hydridae 9000`).
- `hy.send("/adc", value)` goes to the engine as `/<name>/adc value`; take it apart with `route /sensor-1/adc`.
- `hy.on("/led", handler)` is called on an incoming `/led …` (or `/<name>/led …`).
- Without multicast in the network: `hy.setEngine(IPAddress(…), 9000)`.

Installation: copy `HydridaeLink/` to `~/Arduino/libraries/` (or `lib/` of a PlatformIO project).
Example: `HydridaeLink/examples/Sensor`, the patch that goes with it is `examples/esp32.hyp`.

## Checking without a board
The OSC codec and the types of the class are checked on the host (stubs of the ESP32 core 3.x API in `test/`):

```bash
make firmware-test
```

The library was **not built** for a real ESP32 yet (the development environment has no toolchain).
