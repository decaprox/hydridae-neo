# Hydridae

A visual dataflow environment for laboratory automation, in the spirit of Max and Pure Data: connect boxes with wires, and instruments, boards, cameras, calculations and control panels work together while you edit.

![The editor with a signal analysis patch](docs/images/editor.png)

- **The engine is separate from the editor.** `hyd` runs the patch, on a Raspberry Pi beside the instruments if you like; `hy-editor` connects to it over the network. Closing the editor does not stop the patch.
- **Live editing.** Change the patch while it runs: nodes you did not touch keep their state.
- **Devices**: serial, SCPI (TCP, USBTMC), Modbus, MIDI, OSC, MQTT, HTTP, WebSocket, GPIO, BLE multimeters, logic analysers through sigrok, cameras with OpenCV processing.
- **Boards from the patch**: ESP32, ESP32-S3, STM32 Black Pill and Raspberry Pi Pico 2. Choose pins, sensors and stepper motors in the editor; the engine generates and flashes the firmware (with PlatformIO).
- **Your own nodes** in Python right in the patch, as patches (abstractions), or as C++ plugins.
- **Panels**: put the patch's widgets on a panel and show it full screen.

It is young software, developed on Linux. Some devices were not tried on real hardware yet; the documentation says which.

## Build

Linux, x86_64 or aarch64. You need GCC ≥ 13 or Clang ≥ 17, CMake ≥ 3.25, Ninja and Qt ≥ 6.8. Python nodes need Python ≥ 3.14. Other libraries are optional: a feature whose library is missing is left out, and CMake says why.

On Debian forky this installs everything (see the script for the package names):

```bash
sudo scripts/ci/install-deps.sh build
```

```bash
cmake --preset release && cmake --build --preset release
```

To only use the program, leave out the tests: it compiles about half as many files.

```bash
cmake --preset release -DBUILD_TESTING=OFF && cmake --build --preset release
```

CMake remembers the choice in `build/release`; `-DBUILD_TESTING=ON` brings the tests back.

## Run

Start the engine with a patch:

```bash
build/release/bin/hyd serve examples/analysis.hyp
```

and the editor in another terminal:

```bash
build/release/bin/hy-editor 127.0.0.1:7477
```

`hyd run PATCH` runs a patch without the network, `hyd --help` lists the rest. More patches are in [examples/](examples), and every node has a help patch in [examples/help/](examples/help).

**Security.** A patch can run Python code and reach files and devices of the engine's machine. The connection is not encrypted. Open only patches you trust, and do not expose the engine to the internet; set a token with `hyd serve --token` on a shared network.

## Documentation

- **[User guide](docs/guide/README.md)**: the first 15 minutes, how a patch thinks, tutorials, recipes
- **[Nodes](docs/guide/nodes/README.md)**: a page with a picture and an example for each of the 212 nodes; in the editor `F1` opens the example of the selected node ([the bare list](docs/nodes.md))
- [How it works inside](docs/internals/README.md), [design decisions](docs/adr), [what is not done](docs/TODO.md)

## Changing it

Run `make check` before sending a change: it checks the formatting, builds with sanitizers and runs all tests.

The repository is prepared for [Claude Code](https://claude.com/claude-code): `CLAUDE.md` and `docs/INDEX.md` lead it to the right few lines instead of whole files, and the skills `/add-node` and `/add-device` list the steps for the most common changes.

## License

[MIT](LICENSE). Vendored libraries keep their own licenses: [third_party/VERSIONS.md](third_party/VERSIONS.md). Qt is used under the LGPL.
