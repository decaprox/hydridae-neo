# ADR-0006: Devices and protocols

- Status: accepted
- Date: 2026-11-28
- Related questions: Q7, Q9, Q14

## Decision

### The common scheme
- Every kind of device is a crate `hy-io-*` of its own and a cargo feature of `hyd` (all are on by default):
  `ble`, `sigrok`, `midi`, `osc`, `serial`. A build without unneeded system libraries is
  `cargo build -p hyd --no-default-features --features …`.
- A device node never blocks the scheduler. Input-output is in a tokio task (`ctx.spawn`) or in
  a thread of its own (serial, the midir callback); data come to the node as an event through `NodeSender`.
- Device nodes reconnect themselves (BLE, serial) and give their status on a separate outlet
  (`connected`/`open`, `disconnected`/`closed`, `error`), errors go to the node's status.
- Tests use real interfaces without hardware: the sigrok `demo` driver, ALSA "Midi Through",
  UDP on localhost, a pty pair from `socat`. If a tool is missing the test is skipped.

### Bluetooth LE (OW18B)
- `btleplug` (BlueZ over D-Bus). The OWON protocol was reverse-engineered by the community — `docs/devices/ow18b.md`.
- The value is given as a `Quantity` in SI units (V, A, Ω, F, Hz, …), the details as a dictionary.
  The flags (HOLD, REL, AUTO) are given as a raw number for now: their layout has to be checked on the instrument.

### Logic analysers (DSLogic Plus)
- v1 drives `sigrok-cli` as a subprocess: a capture into a temporary `.sr`, an export `-O binary` into
  `Digital`, decoders (`-P`) on the same file. The advantages: no FFI or `unsafe`, no libsigrok
  headers, any sigrok driver works. The drawbacks: captures only in "frames", no streaming;
  starting the process takes tens of milliseconds. Streaming would go through FFI to libsigrok when it is needed.
- DSLogic needs DreamSourceLab's firmware/bitstream files in `/usr/share/sigrok-firmware`
  (see `docs/devices/dslogic.md`).

### MIDI, OSC, serial
- MIDI — `midir` (ALSA). Raw messages + `midiparse`; `midiout` understands `note/cc/pgm/bend`.
- OSC — `rosc` over UDP (tokio). A message is a list `/address arguments…`; bundles are unpacked,
  time tags are not taken into account yet. The host name of `osc.send` is resolved once (not at every send).
- Serial — `serialport` in a separate thread, framing line/SLIP/COBS/raw, reopening after a disconnection.

## The second part (6b)
- The status of a node: `Ctx::set_status` → text under the node, in the inspector and in the **Devices** window (a summary of the nodes
  of the categories device/midi/osc/net with their status and errors). All device nodes set it.
- MQTT — `rumqttc`, a separate connection per node (a shared client per broker later). JSON payload ↔
  values. The password only from `HYD_MQTT_PASSWORD`, not from the patch. The test uses the built-in broker `rumqttd`.
- SCPI — TCP (5025) and USBTMC through the kernel driver (`/dev/usbtmcN`); a strict order of commands, the answer to
  `*IDN?` as the status. VXI-11 and SCPI over serial later. The test uses a fake instrument on TCP.
- HTTP: the client is `ureq` (in `spawn_blocking`), the server is `tiny_http` in a thread of its own (POST → to the patch,
  GET → the last value of the inlet). The WebSocket client is `tokio-tungstenite`. mDNS — `mdns-sd`.
- Modbus — `tokio-modbus` (TCP, RTU through `tokio-serial`), the types u16/i16/u32/i32/f32 (the high word
  first). The test uses a minimal Modbus-TCP server.
- GPIO — `gpiocdev` (chardev, no sysfs). Only reading the list of lines was checked on the development machine.
- ESP32 — an Arduino library `firmware/esp32/HydridaeLink` (its own mini OSC, mDNS: the board `_osc._udp`,
  the engine `_hydridae._udp`). Without the ESP32 toolchain it is checked on the host: a test of the OSC codec and a type
  check against stubs of the core 3.x API (`make firmware-test`).
- OSC: time tags of bundles in the future are delivered at the corresponding moment of logical time.
- `pack.bin`/`unpack.bin` — binary structures (the format of Python's `struct`) for serial and the like.

## Postponed
Streaming capture from sigrok (FFI), VXI-11, a shared MQTT client per broker, a check on real
OW18B/DSLogic/ESP32/Raspberry Pi GPIO.
