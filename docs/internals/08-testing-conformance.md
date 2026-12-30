# 08. Tests and checking behaviour

Sections: 1 principles · 2 levels of tests · 3 golden traces · 4 corpus · 6 sanitizers, fuzzing, properties · 7 performance · 9 when a change is done.
The numbers 5 and 8 are not used: the code refers to the others.

## 1. Principles

1. Behaviour is what is checked: the output on the corpus (section 4) equals the golden traces byte for byte.
2. Tests are deterministic: a virtual clock, fixed seeds (`random seed`), a fixed `wall_base`, no `sleep` for the sake of order.
3. A test that needs an external program or device (`socat`, `sigrok-cli`, `gst-launch-1.0`, MIDI, an MQTT broker) prints `SKIP: reason` when it is missing and does not fail; a separate CI step checks that the full image has 0 skips ([07 §7](07-python-plugins-devices.md)).
4. No test touches the real cameras, instruments, GPIO or Bluetooth devices of the developer's machine.
5. Tests live beside their module (`src/<module>/tests/`); the CTest labels are `core`, `engine`, `nodes`, `proto`, `hub`, `server`, `editor`, `python`, `devices`, `concurrency`, `conformance`, `perf`. `-DBUILD_TESTING=OFF` leaves them out of the build, so a setting of a test target in `CMakeLists.txt` goes inside `if(BUILD_TESTING)`.

## 2. Levels

| Level | Tool | What it checks |
|---|---|---|
| Unit | Catch2 | `Symbol`, `Value`, number formatters, box text, the graph, the patch (byte for byte), `expr`, the postcard codec, serial framers, OSC/MIDI encoders, the OW18B decoder, `sigrok` parsing |
| Nodes | Catch2 + `Harness` | every node on the virtual clock: inputs → the journal of probes; errors, order, time |
| Engine | Catch2 | scheduler, cascade, policies, limits, stubs, `apply_graph`, subpatches/abstractions/`clone`, buses, libraries |
| Hub/client | Catch2 + `LoopbackTransport` | server and client session scenarios without sockets |
| Server | Catch2/QtTest + `QWebSocket` | handshake, roles, token, version, load, a slow client |
| Python/plugins | Catch2 | [07 §1, §2](07-python-plugins-devices.md) |
| Editor | QtTest, offscreen | [06 §15](06-editor.md) |
| Conformance | a script + `hyd trace` | golden traces (section 3) |
| Performance | Catch2 benchmark / separate executables | section 7 |

## 3. Golden traces

### 3.1. The command `hyd trace`

The code is `src/hyd/trace.cpp`.

```
hyd trace PATCH [--lib DIR]… [--plugin FILE]… [--until MS] [--script FILE] [--probe NODE:OUTLET]… [--wall-base NS]
```

- The engine runs on **the virtual clock**; `wall_base` is `--wall-base` (0 by default), so that values depending on time (`waveform.t0`, `collect`) are repeatable. It runs **from event to event**: the next time is the smaller of the scheduler's nearest event
  (`Engine::next_event_time`) and the script's nearest line; `run_until(t)`; then the engine's events are taken and stamped with `now`. Up to `--until` ms (1000 by default, inclusive). More than 10⁷ steps is the error "the trace does not settle".
- **The script** (`--script`) has an event per line, `AT_MS COMMAND …`; `#` starts a comment (if the line has an odd number of `"` there are no comments); the lines are sorted by time, stably. Values are written like the arguments of a box:
  no value — `Bang`, one word is that value (`bang` is `Bang`, not a symbol), several words are a list, `"…"` is a string, `@` is an error.
  - `AT send NODE INLET VALUE` — a value to a node's inlet (`NODE` is a number or `#number`); for example `250 send 3 0 0.5`, `300 send 5 0 "a text"`, `350 send 5 0 set 1 2`;
  - `AT ui NODE VALUE` — the user's input to a widget (`400 ui 7 true`);
  - `AT attr NODE NAME VALUE` — `Engine::set_attr`;
  - `AT load PATH` — replace the patch (the probes are added again).
  The engine's events at time `T` happen **before** the script's lines at time `T`; lines of one time go in the order of the file.
- **Probes** (`--probe N:P`): before loading, a node `__probe` is added to the patch's graph (its id is the next free one, its connection is the last in the fan-out order of the outlet `N:P`), so a probe also sees the values emitted on loading (`loadbang`).
  A probe writes the value to the engine's log (`ctx.post(to_string(value))`), and the tracer turns the line into `probe`; so the order of lines is the true order of events. A probe of a node that does not exist is a `problem` line. A probe inside a subpatch is not supported.
- **The output** (stdout, UTF-8, `\n`) has a line per event, with columns separated by tabs:

```
T_MS<TAB>KIND<TAB>WHO<TAB>TEXT
0.000    problem  -       #3: unknown node type `x`
0.000    log      #6      even: bang            # print / ctx.post
0.000    probe    2:0     0                     # a value reached the probe
100.000  error    #2      expected bang or reset, got `5`
108.000  ok       #2                            # the error is cleared (TEXT is empty)
```

  `T_MS` is the logical time `Time::as_millis_f64` with three decimals (`{:.3}`); `KIND ∈ {log, error, ok, status, probe, problem}`; `WHO` is `#id`, the `node:outlet` of a probe or `-`; for `status` `TEXT` is the status (empty — cleared).
  In `TEXT` the characters `\`, newline, `\r`, tab are written as `\\`, `\n`, `\r`, `\t`. `problem` covers load problems (`LoadReport`), `probe …`, `send: no node #N`, `send: node #N has no inlet P`,
  `ui: #N is not a widget`, `attr: …`, `load: …`. The last line is `# metrics cascades=N deliveries=N aborted=N max_stack=N` (the counters include deliveries to probes).
- Exit codes: 0 — the trace is written (it may have `error`/`problem` lines); 2 — the patch/script cannot be read, an error in the script (`file:line: …`), a wrong argument.
- Non-deterministic sources are not in the corpus: `random` only with `seed`, `camera` only with `@source test`; the tracer gives no asynchronous runtime to device nodes that need one, and they report `engine has no async runtime`.

### 3.2. How they are used

1. The reference is [tests/golden](../../tests/golden/README.md): 103 traces (`MANIFEST.tsv` holds the command of each), checked by `tests/golden/check.sh`, in CTest — `hyd.golden`.
2. Any difference is a failure. The reference is changed only with a deliberate change of behaviour, and the description is edited in the same commit.

### 3.3. Other references

- **The patch format.** `hyd fmt --check` on the whole corpus gives "canonical"; reading and writing return the file byte for byte.
- **The protocol and numbers.** `tests/vectors/protocol-v5.txt`, `tests/vectors/number-format.txt`.
- **The node reference.** `make docs` reproduces `docs/nodes.md` and `examples/help/*.hyp` without a diff.
- **The user guide.** `hyd.guide` (`docs/tools/check_guide.py`, `make guide-check`): the links of `docs/guide/`; the logs quoted after `<!-- trace: PATCH MS [SCRIPT] -->` (the script presses the buttons, `examples/guide/scripts/`); the boxes and wires of ` ```hyd ` blocks; every patch of `examples/guide/` and `examples/nodes/` loads and runs without errors, and those of `examples/nodes/` log what their note says; the SCPI tutorial against `examples/guide/sim/scpi_diode.py`. Nodes with hardware or the network are only loaded, never run. **The pages of the nodes** `docs/guide/nodes/` are put together by `docs/tools/build_nodes.py` (`make guide-nodes`) from the texts `docs/node_texts/`, the ports in `docs/nodes.md`, the examples and the pictures; `hyd.guide` fails when a node has no text, example or picture, an attribute is not described or a page is out of date. Pictures: `make guide-shots`, `make guide-node-shots`, each in a sandbox (`bwrap`: no devices, no network but loopback) with pretend instruments (`docs/tools/pretend_devices.py`); the site with a search: `make site`.

## 4. Corpus

| Set | Use |
|---|---|
| `examples/*.hyp` | `check`, `fmt --check`, `trace` for 3 s; no traces for `camera`, `esp32`, `logic`, `multimeter` (they depend on the machine) |
| `examples/help/*.hyp` | `hyd docs`; `check`, `trace` for 1 s with a script; no traces for device nodes and the camera |
| `examples/guide/*.hyp`, `examples/nodes/*.hyp` | `hyd.guide`: `check`, `trace` for 1 s |
| `examples/libs/*`, `libs/` | abstractions, `hylib.toml`, versions, cycles, reloading |

## 6. Sanitizers, fuzzing, properties

- **ASan+UBSan** is the main preset `dev`; **TSan** is the job `tsan` on the label `concurrency` (scheduler + inbox, hub + server, the Python worker, plugins with `emit_async`, `IoRuntime`).
  Suppressions in `tsan.supp` are allowed only with a comment saying why and a link to a task.
- **Fuzzing** (libFuzzer) is not done yet ([TODO](../TODO.md)). Worth checking: the postcard decoder (`ClientMsg`, `ServerMsg`), patch parsing (`Patch::from_json_str`), `parse_box`, `Expr::compile`/`Program::compile`, the SLIP/COBS framers, parsing `hylib.toml`/version requirements, the OSC decoder. The criterion: no crashes or leaks, no hangs > 1 s on an input.
- **Properties** (simple generation without an external library, or `rapidcheck`): `decode(encode(x)) == x` for all protocol messages; `parse_box(format_box(b)) == b`; `Snapshot::apply(diff(a, b)) == b`; `reorder` keeps the set of targets and renumbers them `0..n`;
  `encapsulate` keeps the set of outside connections; `Graph` does not reuse ids.
- **Static analysis**: `clang-tidy` (CI) and `-Werror`; `cppcheck` is optional.
- **Coverage**: the preset `coverage` (gcov/llvm-cov); the target is ≥ 85 % of lines in `core`, `expr`, `engine`, `protocol`, `hub`, `nodes_std`; no hard threshold for the GUI and devices.

## 7. Performance (the preset `perf`, not part of an ordinary `ctest`)

`tests/perf/baseline.json` holds the numbers of the previous (Rust) implementation; C++ must be no worse: a regression > 20 % is an error. It is run by `hy-bench` on the preset `release`. The table is read by `tests/perf/check_baseline.py`.

| Benchmark | What it measures |
|---|---|
| `bench_cascade_chain` | a chain of 1000 `+ 1`: deliveries/s on one core |
| `bench_fanout` | one outlet → 1000 targets; a heavy value (an `Array` of 1 MB) — no copies (the reference count) |
| `bench_deep_graph` | 10,000 nodes in a cascade: the time of one cascade |
| `bench_metro_jitter` | `metro 1` for 30 s without load and under load (4 background threads): the histogram `lateness` (buckets 50 µs…10 ms) |
| `bench_hub_diff` | `Snapshot::diff` on 5000 nodes with 1 change |
| `bench_postcard` | encoding/decoding a `Snapshot` of 5000 nodes; `UiStates` with a `Waveform` of 100,000 points |
| `bench_ui_pipeline` | "slider → `+` → indicator" through the server on localhost: the latency p50/p95/p99 |
| `bench_editor_paint` | `PatchView::paintEvent` on 500 nodes / 800 connections: ms per frame |
| `bench_video` | `video`: frames/s and CPU at 640×480@15 |

The targets are in [01 §10](01-architecture.md).

## 9. When a change is done

1. `make check` is green (`dev` with ASan/UBSan and `core-only`); for code with threads — `ctest --preset tsan` too.
2. The golden traces match, or their change is deliberate and described.
3. A new node has a description, ports, an example (a help patch) and a test; `make docs` gives no diff.
4. The public contracts ([README](README.md)) are not changed, or the change has an ADR.
5. The chapter that describes the behaviour is updated; `make docs-index`.
