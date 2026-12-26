# ADR-0012: The move to C++/Qt

- Status: accepted
- Date: 2026-11-30
- Related tasks: M0-05 (HYD-8); how it is made is in `docs/internals/`
- Refines: ADR-0001…0011 (they stay in force unless `docs/internals/` says otherwise; ADR-0008 "The editor on iced" is replaced by decision D3, ADR-0011 is an unrealized study of WASM; both are removed and are in the git history)
- Extended by: ADR-0013 (the `cv.*` nodes, M10), ADR-0014 (plugin ABI v2, M8-01)

## Context

Hydridae is a dataflow environment for laboratory automation: the engine, standard nodes, protocol v5, the editor,
Python, plugins, devices, cameras. The reference implementation was in Rust, commit `485399e` (phases 1–8, ≈35 thousand lines,
136 node types). It was decided to rewrite the project in C++23 + Qt 6, keep the public contracts and leave the Rust
version as the oracle of the tests. This ADR records the decisions so that the documentation can refer to them;
the decisions themselves are not reconsidered here.

## Decision

### D1–D14

| # | Decision | Reason |
|---|---|---|
| D1 | The public contracts are kept byte for byte (the list is below); the exception is the C ABI of plugins (D7) | Rust is the oracle; patches and libraries work; migration in parts |
| D2 | The core (`core`, `expr`, `engine`, `hub`, `protocol`, `client`, `nodes_std`) is standard C++23 without Qt; Qt only in the server's transport, input-output, the editor | Deterministic tests without `QCoreApplication`; a headless build for Raspberry Pi; checked by the build `-DHY_QT=OFF` |
| D3 | The editor is Qt Widgets + our own canvas on `QPainter`, not Qt Quick (Q-C) | The canvas of the Rust version is carried over 1:1; menus, docks, several windows; `QTest` and `QWidget::grab()` |
| D4 | Input-output is Qt (`Network`, `WebSockets`, `SerialPort`, `Bluetooth`) on a dedicated IO thread; the boundary with the engine is `IoRuntime`/`NodeSender` | The counterpart of the tokio runtime; device nodes do not block the scheduler |
| D5 | Only Qt modules under the LGPL: not `Charts`, `Graphs`, `MQTT`, `HttpServer`, `DataVisualization` | The project's license is MIT (Q-B) |
| D6 | Python is pybind11 (embed); the SDK `python/hydridae/__init__.py` is copied unchanged | The contract "engine ⇄ SDK" is already fixed by the functions `_invoke`, `_create_*`, `_load_library` |
| D7 | Plugins are a new C ABI v2 (v1 is dropped), the header `hy_plugin.h` and a C++ SDK | Freedom of design; the C++ engine does not load Rust plugins, there are no cross tests; the contents are in ADR-0014 |
| D8 | `sigrok-cli` and `gst-launch-1.0` are subprocesses behind `CaptureBackend`/`FrameSource` | libsigrok is GPL; the decision of ADR-0006/0007 still holds |
| D9 | CMake ≥ 3.28 + Ninja, C++23, GCC ≥ 13 / Clang ≥ 17, Qt ≥ 6.8 LTS | `std::expected`, `std::move_only_function`, `std::format`; Qt 6.8 is supported until 2029-10 |
| D10 | Errors are `std::expected`; exceptions do not cross the boundaries of subsystems and node handlers | A predictable hot path; foreign code must not bring the scheduler down |
| D11 | Memory safety is discipline: immutable `shared_ptr<const T>`, nodes bound to the scheduler thread, ASan/UBSan/TSan in CI | In Rust the compiler gave this |
| D12 | Tests: a port of the Rust tests + golden traces from the oracle + CTest | Behaviour is accepted, not "similar code" |
| D13 | The client session is a separate library `hy::client` without a GUI; the transport is substituted | One session for the editor, tests and tools; hub ⇄ client without sockets |
| D14 | Function names are `snake_case`, as in Rust | Porting "line by line", comparing by eye |

### Answers to Q-A…Q-K

| # | Decision | The rejected alternative |
|---|---|---|
| Q-A | The contracts byte for byte; the exception is the plugin ABI (v2) | A free redesign of the protocol and format: a separate design, the oracle and the stages are lost |
| Q-B | **The MIT license**; Qt MQTT, Qt Charts, libsigrok are not used | GPL: Qt MQTT/Charts and libsigrok would simplify M9–M10 but would bind the whole binary |
| Q-C | Qt Widgets | Qt Quick: chapter 06 would have to be rewritten |
| Q-D | Linux x86_64 and aarch64 | Windows/macOS: `Subprocess`, `DynLib`, paths, serial/BLE are a separate stage |
| Q-E | **OpenCV is mandatory** (the nodes `cv.*` and `py` with `cv2`; the contents are in ADR-0013, M10) | An optional OpenCV with a pure implementation: an easier build on a Pi |
| Q-F | **A new repository `hydridae-neo`, only C++, CMake at the root**; the Rust tree stays in the former repository | `cpp/` inside the Rust repository: CI builds both trees |
| Q-G | libmosquitto | Eclipse Paho C or our own MQTT 3.1.1 on `QTcpSocket` |
| Q-H | **Only Python 3.14** | 3.12 (target 3.14): more distributions, harder free-threading |
| Q-I | Editing the Rust repository (`hyd trace`) is allowed; done | Golden traces from the test journals (`Harness::journal`): more expensive |
| Q-J | `Qt Bluetooth` | Direct D-Bus calls (`QtDBus`) in case of problems with BlueZ |
| Q-K | Connections are orthogonal polylines, type colours stay (the style "technical drawing / block diagram") | A cubic Bézier; monochrome with type markers |

### The fixed contracts

| Contract | Version | Normative source |
|---|---|---|
| Patch format `.hyp` | `version: 2`, canonical writing byte for byte | `02-core §7`, ADR-0004, ADR-0009 |
| Protocol client ⇄ engine | `PROTOCOL_VERSION = 5`, WebSocket + postcard, port 7477 | `04-protocol-server`, `src/protocol` |
| Python SDK | the module `hydridae` | `python/hydridae/__init__.py` |
| Library manifest | `hylib.toml` | ADR-0009 |
| The `hyd` CLI | commands and flags | `03 §13` |
| ESP32 firmware (`HydridaeLink`) | OSC/UDP + mDNS | `firmware/esp32/`, not affected |
| Node reference | `docs/nodes.md`, `examples/help/*.hyp` | generated by `hyd docs`; no diff |

**Not in the list:** the plugin ABI — `ABI_VERSION = 2`, v1 is not supported (D7, ADR-0014).

All of the internals change freely; the ids of hidden nodes must be ≥ `0x8000_0000` and stable for the life of
an instance.

### The source of truth

1. Where the observed behaviour differed, the Rust code decided (an error of the specification, to be corrected).
2. How the program is made inside is decided by `docs/internals/`.
3. ADR-0001…0011 stay in force unless `docs/internals/` says otherwise.

## Consequences

- The Rust version is the oracle: 103 golden traces (`tests/golden/`), a performance baseline (`tests/perf/`);
  stages are accepted by behaviour, not by the similarity of the code.
- Rust plugins (`hy-plugin-example`) are not loaded by the C++ engine; plugins are rewritten for ABI v2.
- Memory: Rust gave safety by the compiler, in C++ it is a procedure (D11); the price is ASan/UBSan/TSan in CI.
- MIT and LGPL only: some convenient libraries (Qt MQTT, Charts, libsigrok) are not available; devices are made through
  subprocesses and libmosquitto.
- Python 3.14 and the mandatory OpenCV narrow the circle of distributions and complicate the build on a Raspberry Pi.
- The new repository does not carry the history of Rust; links to the reference are written as `rust:path` with the commit `485399e`.
- Windows/macOS are not supported or tested.
- A change of any of D1–D14, Q-A…Q-K or the contracts goes only through a new ADR agreed with the project's owner.
