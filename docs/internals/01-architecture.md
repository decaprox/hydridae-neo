# 01. Architecture

Sections: 1 principles · 2 processes and threads · 3 modules · 4 Qt: what is allowed · 5 third-party libraries ·
6 ownership and errors · 7 build · 8 style · 9 CI · 10 non-functional requirements.

## 1. Principles

1. **The engine and the editor are separate processes connected only by the network** (ADR-0001). The editor does not
   run nodes and does not hold widget state; the client connects over WebSocket even to `localhost`.
2. **One scheduler thread** owns the graph and every node instance (ADR-0002). Nodes need no
   locks. Everything external enters the scheduler through the inbox queue.
3. **A node handler does not block and does no IO.** IO happens on the IO thread or on the node's own thread,
   and the result comes back as an event.
4. **Determinism.** The same input and logical time give the same output; this is tested on
   a virtual clock without sleeping.
5. File paths refer to the engine's machine; the client does not assume that it runs on the same one.

## 2. Processes and threads

```
┌───────────────────────────── hyd (process) ──────────────────────────────────┐
│ Scheduler thread (std::thread, owns Engine and every Node)                   │
│   inbox (MPSC) ◄── NodeSender::send / EngineHandle::send / ::call            │
│   event queue (time, seq), depth-first cascades                              │
│                                                                              │
│ IO thread (QThread + QEventLoop)  ── QtIoRuntime ──┐                         │
│   QWebSocketServer (client sessions)               │ IoTask::start/stop      │
│   QSerialPort, QUdpSocket, QTcpSocket, QWebSocket, │                         │
│   QNetworkAccessManager, QLowEnergyController      │                         │
│                                                                              │
│ Node threads (std::jthread): reading subprocesses (sigrok, gst), JPEG        │
│   encoding, CV operations, libmodbus, libgpiod, USBTMC, mosquitto-loop       │
│ Python worker (one thread, GIL) for @async nodes                             │
└──────────────────────────────────────────────────────────────────────────────┘
                         │ WebSocket (binary postcard frames)
┌───────────────────────────── hy-editor (process) ────────────────────────────┐
│ Qt main thread: GUI, the client's QWebSocket, hy::client::Session            │
└──────────────────────────────────────────────────────────────────────────────┘
```

Threading rules (**MUST** be followed; checked by TSan and in review):

- **T1.** Only the scheduler thread touches `Engine`, `Node`, `Ctx`, `Hub`. The exceptions are the thread-safe
  entry points: `EngineHandle::send`, `EngineHandle::call`, `NodeSender::send`, `IoRuntime::post`.
- **T2.** The scheduler thread must not make blocking system calls or wait for other threads.
  The only allowed wait is the scheduler's own `condition_variable` on an empty queue.
- **T3.** A message from any thread to a node goes only through `NodeSender` (it carries the node's `generation`; late
  messages are dropped by the engine).
- **T4.** Qt objects are created and live on one thread. Between threads, only `QMetaObject::invokeMethod`
  with `Qt::QueuedConnection` or `IoRuntime::post`. Qt objects of IO nodes are created on the IO thread (in `IoTask::start`).
- **T5.** Data between threads is immutable `Value`s (`shared_ptr<const T>`) or moved messages.
  There is no shared mutable state except what T1 lists.
- **T6.** Shutdown: first the server stops accepting clients, then the scheduler stops
  (`on_stop` of every node, cancellation of `IoTask`s), then the IO thread, then Python (do not call `Py_Finalize`
  while Python threads are alive; finish the worker beforehand).
- **T7.** Any exception that escapes a node handler is caught at the call boundary in the
  scheduler and becomes a node error (`ctx.error(what())`); the scheduler keeps running.

**X-04, X-47.** Real time on a PREEMPT_RT kernel (`hy::sys`, `rt.hpp`). `hyd run|serve --rt MODE`
(also `HYD_RT`): `auto` (default) — on if the kernel is PREEMPT_RT (`/sys/kernel/realtime` = `1`, otherwise
`PREEMPT_RT` in `uname -v`: mainline kernels since 6.12 have no such file); `on` — on any kernel; `off` — never.
On means: the scheduler thread runs in `SCHED_FIFO | SCHED_RESET_ON_FORK` with priority `--rt-prio N`
(1..98, default 49 — below the interrupt threads of an RT kernel (50), on which device IO depends; `--rt-prio`
without `--rt` and `HYD_RT` means `on`), with `--rt-cpu N` it is pinned to a CPU (for example one isolated with
`isolcpus`), and 256 KB of the scheduler's stack is touched in advance; the process memory is locked with
`mlockall(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT)` (pages are locked as they are touched: thread stacks are not
filled whole), glibc `malloc` does not return up to 64 MB of freed memory to the kernel, blocks from 8 MB go through `mmap`
(`--mlock` / `--no-mlock` work independently of the mode; with a finite `RLIMIT_MEMLOCK` and not as root the memory is
not locked at all, otherwise allocations would start failing later). Threads started by the scheduler itself
(Python, devices) get the ordinary policy because of `RESET_ON_FORK`; the IO and Qt threads and the library watcher
start before it and are ordinary too. The locks that the scheduler thread shares with ordinary-priority threads
(the inbox, the queues of `QtIoRuntime` and `Mailbox`, the server's send queue) are `hy::sys::PiMutex` with priority
inheritance (`PTHREAD_PRIO_INHERIT`; the condition variable is `PiCondition` on `CLOCK_MONOTONIC`): an ordinary-priority
holder of the lock finishes its work at the scheduler's priority. A refusal by the system (no `RLIMIT_RTPRIO` /
`CAP_SYS_NICE`, too small `RLIMIT_MEMLOCK`) is a warning with a hint, not a failure: the engine runs at ordinary
priority. The outcome is the log line `realtime: …` (`serve` — always, `run` — on a refusal and in `--stats`).
The `.deb` service sets `LimitRTPRIO=98`, `LimitMEMLOCK=infinity` and `HYD_RT=auto` in `/etc/default/hydridae`.

### 2.1. IoRuntime: the boundary between the engine and Qt

The engine knows nothing about Qt. Nodes with IO get an abstraction:

```cpp
namespace hy {
// An IO task of a node. start() and stop() are called on the IO thread; so is the destructor.
class IoTask {
 public:
  virtual ~IoTask() = default;
  virtual void start(NodeSender out) = 0;   // create sockets/timers, begin reading
  virtual void stop() = 0;                  // idempotent; after stop() out.send() does nothing
};

class IoRuntime {
 public:
  virtual ~IoRuntime() = default;
  // Hands the task to the IO thread. Returns a thread-safe cancellation handle.
  virtual IoHandle run(std::unique_ptr<IoTask> task) = 0;
  virtual void post(std::move_only_function<void()> fn) = 0;   // to the IO thread
};
}
```

- `Ctx::spawn(std::unique_ptr<IoTask>)` gives the task to the `IoRuntime` and remembers the `IoHandle`; when the node is
  deleted or recreated, the engine calls `IoHandle::cancel()` (which queues `stop()` on the IO thread).
- `hy::io_runtime` (Qt) implements `QtIoRuntime`; for tests there are `ManualIoRuntime` (runs tasks on the
  calling thread when the test says so) and `NullIoRuntime` (the error "engine has no async runtime";
  `ctx.spawn` returns `false`).
- Nodes that do not need Qt (subprocesses, `libmodbus`, `libgpiod`) use `std::jthread` and
  `NodeSender` directly; they do not need `IoRuntime`.

## 3. Modules

Paths are relative to the repository root.
The namespace is `hy`; CMake targets are `hy::<name>`.

```
CMakeLists.txt  CMakePresets.json  cmake/  Makefile (a wrapper around the presets)
src/<module>/include/hy/<module>/*.hpp   src/<module>/*.cpp   src/<module>/tests/*.cpp
third_party/            # vendored headers pinned by hash (nlohmann/json, Catch2, pocketfft…)
python/hydridae/        # the Python SDK (embedded into the engine)
libs/ examples/ docs/ firmware/   # abstraction libraries, examples and help patches, documentation, ESP32 firmware
tests/golden/ tests/vectors/   # golden traces and reference vectors (see 08)
```

| CMake target | Crate of the previous version | Qt | Depends on | Contents |
|---|---|---|---|---|
| `hy::sys` | — | no | — | `Subprocess` (posix_spawn + pipes), `FileWatcher` (polls every 1 s), `DynLib` (dlopen), paths, environment |
| `hy::core` | `hy-core` | no | `sys`, nlohmann/json (parsing only) | `Symbol`, `Value`, `PortType`, `Policy`, `Ports`, `NodeDoc`, `Graph`, `Patch` (reading/writing, migrations), box text, subpatches (`Subst`, `encapsulate`) |
| `hy::expr` | `hy-expr` | no | — | lexer, parser, compiler of formulas into closures |
| `hy::engine` | `hy-engine` | no | `core` | `Scheduler`, `Engine`, `Node`, `Ctx`, `Registry`, `Library` manager, `testing::Harness`, metrics |
| `hy::protocol` | `hy-protocol` | no | `core` | message types, postcard codec, `Snapshot::diff/apply` |
| `hy::hub` | `hy-server/hub.rs` | no | `engine`, `protocol` | `Hub`: clients, the editor lock, undo/redo, scopes, subscriptions, value streams |
| `hy::client` | `hy-editor/session.rs` | no | `protocol` | `Session` (a mirror of the state), the abstract `Transport` |
| `hy::nodes_std` | `hy-nodes-std` | no | `engine`, `expr`, pocketfft, libjpeg-turbo | every standard node of the categories io, time, math, flow, store, array, structure, ui, bus |
| `hy::esp32` | — | no | `core`, nlohmann/json | firmware of the `esp32` node: the board map, the configuration (JSON), the binary protocol, the PlatformIO project generator (07 §4.2); its model also serves the designer in the editor |
| `hy::io_runtime` | tokio | Core | `engine` | `QtIoRuntime` + the helper `QtTask` |
| `hy::server` | `hy-server/lib.rs` | Core, Network, WebSockets | `hub`, `io_runtime` | `QWebSocketServer`, the send queue with priorities |
| `hy::client_qt` | `hy-editor/net.rs` | Core, WebSockets | `client` | the `QWebSocket` transport |
| `hy::python` | `hy-python` | no | `engine`, pybind11, CPython 3.14 | the `py` node, `.py` libraries, value converters |
| `hy::plugin_api` | `hy-plugin-api` | no | `engine`, `sys` | `hy_plugin.h` (C), the loader, the C++ SDK (`hy/plugin_sdk.hpp`) |
| `hy::io_serial/osc/net/scpi` | `hy-io-*` | Core, Network, SerialPort, WebSockets | `io_runtime`, `nodes_std` | device nodes (see 07) |
| `hy::io_esp32` | — | Core, SerialPort | `esp32`, `io_runtime`, `nodes_std` | the `esp32` node: the port and the PlatformIO process on the IO thread (07 §4.2) |
| `hy::io_midi` | `hy-io-midi` | no | RtMidi | |
| `hy::io_mqtt` | `hy-io-mqtt` | no | libmosquitto | |
| `hy::io_ble` | `hy-io-ble` | Core, Bluetooth | `io_runtime` | BLE scanning, `ow18b` |
| `hy::io_modbus` | `hy-io-modbus` | no | libmodbus | |
| `hy::io_gpio` | `hy-io-gpio` | no | libgpiod ≥ 2 | |
| `hy::io_sigrok` | `hy-io-sigrok` | no | `sys` | the `sigrok-cli` subprocess |
| `hy::cv` | `hy-cv` | no | `sys`, libjpeg-turbo, libpng, OpenCV | `camera`, `cv.*`, `image.*`, `video` |
| `hy-editor` (executable) | `hy-editor` | Widgets, Gui, Core | `client_qt`, `client` | the editor |
| `hyd` (executable) | `hyd` | Core (opt.) | everything above, by flags | the daemon and the CLI |
| `hy-plugin-example` | `hy-plugin-example` | no | `plugin_api` | an example plugin in C++ |

Dependency rules (**MUST** hold, CI checks them):

- Dependencies go down the table; there are no cycles; `hy::core`, `expr`, `engine`, `protocol`, `hub`, `client`,
  `nodes_std`, `python`, `plugin_api`, `cv`, `io_midi/mqtt/modbus/gpio/sigrok` **do not link Qt**.
- A build with `-DHY_QT=OFF` gives `hyd` with the commands `run/check/fmt/list-nodes/docs/libs`, without `serve`
  and without the Qt devices. This configuration is a mandatory CI job.
- Devices are switched by CMake options: `HY_WITH_BLE`, `_MIDI`, `_SIGROK`, `_OSC`,
  `_SERIAL`, `_MQTT`, `_NET`, `_SCPI`, `_MODBUS`, `_GPIO`, `_CV`, `_PYTHON`, `_PLUGINS`; by default
  everything whose dependencies are found is on (`find_package` with `QUIET` and a clear message
  such as "disabled: no libdbus").

## 4. Qt: what we use

The minimum is **Qt 6.8 LTS** (supported until 2029-10); the target is the current LTS; CI builds on 6.8 and on the newest
LTS (6.12 at the end of November 2026). See [Qt Releases](https://doc.qt.io/qt-6/qt-releases.html) and
[the Qt 6.12 release news](https://www.phoronix.com/news/qt-6.12-lts-released).

| Qt module | License | Where |
|---|---|---|
| Core, Gui, Widgets | LGPL | the editor; Core — in IO |
| Network, WebSockets | LGPL | server, client, `http.*`, `ws.client`, `osc.*`, `scpi` (TCP) |
| SerialPort | LGPL | `serial` |
| Bluetooth | LGPL | `ble.scan`, `ow18b` |
| Test | LGPL | editor tests |
| **Not used**: MQTT, Charts, Graphs, Data Visualization, HTTP Server | GPLv3/commercial | see below |

According to the official list [Qt Modules](https://doc.qt.io/Qt-6/qtmodules.html), Qt MQTT and Qt Charts
are add-ons under a commercial license or GPLv3; Qt HTTP Server is listed there as a
technology preview. Check the license of Qt Serial Bus in
[Qt Licensing](https://doc.qt.io/qt-6/licensing.html) before using it; it is not needed now
(Modbus goes through `libmodbus`). The rule: **every new Qt module is checked against the license table before
it is added to `find_package`**; the CI script `scripts/check_qt_modules.py` fails if `CMakeLists`
mentions a module that is not on the whitelist.

## 5. Third-party libraries

| Purpose | Choice | License | How it is taken | Alternative |
|---|---|---|---|---|
| JSON (parsing only) | nlohmann/json 3.x | MIT | vendored | simdjson |
| Core tests | Catch2 v3 | BSL-1.0 | vendored/FetchContent | doctest |
| GUI tests | QtTest | LGPL | Qt | — |
| FFT | pocketfft (C++ header-only) | BSD-3 | vendored | KissFFT |
| JPEG | libjpeg-turbo (TurboJPEG API) | BSD/IJG | system | stb_image_write |
| PNG | libpng | libpng | system | lodepng |
| Python | CPython 3.14 + pybind11 ≥ 3.0 | PSF / BSD | system + FetchContent | — |
| MIDI | RtMidi | MIT-like | system/vendored | ALSA seq directly |
| MQTT | libmosquitto (client) | EPL-2.0/EDL-1.0 | system | Eclipse Paho C |
| Modbus | libmodbus | LGPL-2.1+ | system | our own RTU/TCP codec |
| GPIO | libgpiod ≥ 2.0 | LGPL-2.1+ | system | ioctl chardev v2 directly |
| mDNS | Avahi (client) | LGPL-2.1+ | system | a minimal RFC 6762 on `QUdpSocket` |
| Logic analyzer | `sigrok-cli` (subprocess) | GPL, **not linked** | runtime | — |
| Cameras | `gst-launch-1.0` (subprocess) | LGPL, not linked | runtime | GStreamer API + appsink |
| CV | OpenCV ≥ 4.6 (required, Q-E) | Apache-2.0 | system | — |
| TOML (`hylib.toml`) | toml++ | MIT | vendored | our own parser of a subset |
| String formatting | `std::format` | — | C++20 | — |

How a library is chosen: it must be in Debian/Raspberry Pi OS, have a license that allows
distribution under MIT/Apache-2.0/LGPL, and need no FFI wrappers. Versions of vendored headers
are pinned in `third_party/VERSIONS.md` together with a hash.

## 6. Ownership, errors, memory

**Values.** `Value` is immutable and copied in O(1): heavy types live in `std::shared_ptr<const T>`.
A change is copy-on-write through `make_mut(shared_ptr<const T>&)`: if `use_count() == 1`, change in
place (with a `const_cast` hidden in this one helper), otherwise copy. Pointers and references into a
`Value` do not outlive the handler call.

**Nodes.** `std::unique_ptr<Node>` belongs to a `Slot` in `Engine`. Nobody but `Engine` keeps a `Node*`.
A node's asynchronous tasks hold a `NodeSender` (id + generation + a weak reference to the inbox), not a `Node*`.

**Errors.**
- Errors are returned as `std::expected<T, std::string>` (node factories, patch parsing, library loading).
- Exceptions are acceptable for programmer errors and `std::bad_alloc`; **no exception leaves**
  a node handler, a Qt callback, a C library callback, a function exported by a plugin, or a thread. Every such
  boundary has `try { … } catch (...) { … }`; in the scheduler this becomes `ctx.error()`.
- A node error is `ctx.error(msg)` (a status on the node), not an exception and not an `assert`.
- `HY_ASSERT(cond)` is for invariants; in Release it becomes a log line plus a node error, not an `abort`,
  except for scheduler invariants (there it is `abort` with a dump of the state).

**Forbidden:** manual `new`/`delete`, `std::shared_ptr` for owning a node, mutable `static` state
(except the `Symbol` interner and the registry of `Value` types), `std::thread::detach`, a `QObject` with a parent from another
thread, `reinterpret_cast` outside the FFI layer of `plugin_api`/`python`.

**Numbers.** Every `double → int64` conversion goes through the explicit function `to_i64_saturating`
(NaN → 0, saturation at the limits): otherwise it is undefined behaviour in C++. This matters
for `to_i64_lossy`, `array.get` indices and counters.

## 7. Build

```bash
cmake --preset dev && cmake --build --preset dev && ctest --preset dev    # make check does the same
```

Presets: `dev` (Debug, ASan+UBSan), `tsan`, `release` (`-O2 -g`), `rpi` (aarch64, a native build on a Pi or
a cross toolchain), `core-only` (`HY_QT=OFF`), `coverage`.

- Standard: `CMAKE_CXX_STANDARD 23`, extensions off. Warnings: `-Wall -Wextra -Wpedantic
  -Wconversion -Wshadow -Werror` (vendored code is `SYSTEM`).
- `make check` (a wrapper): `clang-format --dry-run -Werror`, the `dev` build, `ctest`, then `core-only`. Mandatory before a commit.
- Installation: `cmake --install` puts `hyd`, `hy-editor`, `python/hydridae`, `libs/`, `docs/` into the prefix; `.deb` packages
  come from CPack.
- The server package (X-14, 2026-12-05): `cmake/HyPackaging.cmake` + `packaging/deb/`.
  On a Pi: `cmake --preset rpi -DHY_PACKAGE_VERSION=…`, `cmake --build build/rpi --target hyd`, `cd build/rpi && cpack`
  → `hydridae_<version>_arm64.deb` (dependencies from `dpkg-shlibdeps`). The package holds `/usr/bin/hyd`, `hydridae.service`
  (enabled and started on installation), `/etc/default/hydridae` (a conffile), the wrapper `/usr/lib/hydridae/hyd-service`.
  By default the service runs as `root`; `HYD_USER=<name>` in `/etc/default/hydridae` runs it as another user
  (the wrapper drops privileges through `setpriv` with that user's groups and `HOME`). It listens on `0.0.0.0:7477`, the patch root is
  `/var/lib/hydridae`; `postinst` creates the token in `/etc/hydridae/token` (root only), `HYD_TOKEN_FILE=` means no token;
  `HYD_TRUST="loopback 192.168.1.0/24"` — where clients may enter from without a token (X-44; empty — everyone needs the token).
  The package for trixie has no Python (trixie ships Python 3.13, 3.14 is needed).
- Reference generation: `make docs` = `hyd docs --out docs/nodes.md --patches examples/help`; CI checks that
  the result does not change the git tree (so a node without documentation is caught at once).

## 8. Code style

- `clang-format` (Qt-like formatting: LLVM base, 100 columns, `IndentWidth: 4`, braces of functions and classes on their own line (names follow `.clang-tidy`, not Qt)), `clang-tidy` (`bugprone-*`,
  `performance-*`, `modernize-*`, `cppcoreguidelines-*` without the noise: the list is in `.clang-tidy`).
- Types are `PascalCase`, functions and variables `snake_case`, members have the suffix `_`, constants are `kConstant`, macros
  `HY_…`. Headers are `.hpp`, implementations `.cpp`; public headers of a module are in `include/hy/<module>/`.
- One node type is one `register_*` function and one `NodeDoc`; every node of the standard library has a
  description, port documentation, an example (a help patch) and a test.
- Comments only where the "why" is not obvious; module documentation is in `docs/`.

## 9. CI

Jobs (all **MUST** be green to merge):

1. `build-dev` (ASan+UBSan) + `ctest`.
2. `build-tsan` + the subset `ctest -L concurrency` (scheduler, hub, server, Python worker, plugins).
3. `core-only`: a build without Qt and without devices, `ctest -L core`.
4. `format-tidy`: clang-format and clang-tidy on the changed files.
5. `conformance`: the golden traces against the reference ([08](08-testing-conformance.md)).
6. `docs-in-sync`: `hyd docs` does not change the tree; the generated reference equals the committed one.
7. `aarch64`: a native build and `ctest` on a Raspberry Pi (nightly; for a PR — a cross build without running).
8. `qt-modules`: the whitelist of Qt modules.

Implementation: `bitbucket-pipelines.yml` (Bitbucket Pipelines) and `scripts/ci/`. The nightly job 7 is the `custom` pipeline `aarch64-nightly` on a self-hosted `linux.arm64` runner; the schedule and the runner are set up in Bitbucket, not in the file.

## 10. Non-functional requirements

Targets; compared with `tests/perf/baseline.json` ([08 §7](08-testing-conformance.md)):

| Metric | Target |
|---|---|
| Jitter of `metro 1` without load (Linux, ordinary priority) | p99 ≤ 1 ms, max ≤ 5 ms; with `--rt-prio` p99 ≤ 200 µs (`hy-bench metro-jitter --rt-prio N`) |
| Cascade throughput | ≥ 5·10⁶ deliveries/s on one core (a chain of `+ 1`) |
| A cascade of 10,000 nodes | ≤ 10 ms |
| Latency "slider → indicator" over localhost | ≤ 50 ms p95 |
| Editor: pan and zoom, 500 nodes | ≥ 60 frames/s on a laptop, ≥ 20 on a Raspberry Pi 5 |
| `hyd serve` on a Raspberry Pi 4: a simple patch, one client | ≤ 15 % of one core, ≤ 80 MB RSS |
| Memory per node (without the node's state) | ≤ 512 bytes |
| Start of `hyd run examples/hello.hyp` | ≤ 100 ms (without Python) |
