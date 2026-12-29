# Hydridae

A dataflow environment for laboratory automation (in the spirit of Max/Pd): `hyd` is the engine that owns and runs a patch, `hy-editor` is a Qt Widgets client that connects to it over WebSocket. C++23, Qt ≥ 6.8, Linux.

## Find things cheaply

- **Start at `docs/INDEX.md`**: every section of the docs with its line range. Read `sed -n 'A,Bp'` of the one section you need, never a whole chapter. One node of `docs/nodes.md` is one short entry, its line is in the index.
- Code: `src/<module>/`, public headers in `src/<module>/include/hy/<module>/`, tests in `src/<module>/tests/`.
- Comments like `06 §5` point to section 5 of `docs/internals/06-*.md`; `X-40` to `docs/internals/09-changes.md`; `ADR-0009` to `docs/adr/`. Tags like `M12-06`, `H-705`, `HYD-88` are old task numbers: ignore them.

| To change | Look in |
|---|---|
| a standard node | `src/nodes_std/<family>.cpp` (map: 05 §2) — skill `add-node` |
| a device, a board sensor | `src/io_<x>/`, `src/esp32/`, `firmware/esp32/hyserial/hylink.h` — skill `add-device` |
| image processing | `src/cv/` (the table of operations: `ops_table.cpp`) |
| scheduler, node interface, live edits | `src/engine/` |
| values, patch format, box text | `src/core/` |
| protocol messages; who sends what | `src/protocol/`; `src/hub/`, `src/server/`, `src/client/` |
| editor logic without widgets; the widgets | `src/editor_core/`; `src/editor_widgets/` |
| the command line of `hyd` | `src/hyd/` |
| the user guide; the example behind `F1` | `docs/guide/`, `examples/guide/`; `examples/nodes/` (`make guide-check`, `make guide-shots`) |
| Python nodes; plugins | `src/python/`, `python/hydridae/`; `src/plugin_api/` |

Do not read `third_party/`, `tests/golden/`, `tests/vectors/`, `examples/help/`, `build/` without need: they are large or generated.

## Build and test

```bash
cmake --preset dev && cmake --build --preset dev 2>&1 | tail -20    # Debug, ASan+UBSan
ctest --preset dev -R nodes_std 2>&1 | tail -20                     # the tests of what you changed
make fmt                                                            # clang-format
make check 2>&1 | tail -40                                          # everything, before a commit
```

- While working build one target and run its tests: `cmake --build --preset dev --target hyd` and `ctest --preset dev -R <module>`. The full `make check` takes minutes.
- Try a node without the editor: `build/dev/bin/hyd run PATCH --duration 2`, or `hyd trace PATCH` (virtual clock, repeatable).
- `editor_widgets.view` measures drawing speed and may fail on a loaded machine: run it again alone.
- A test that lacks a program or device prints `SKIP: reason`. Tests must not touch real cameras, instruments, GPIO or Bluetooth.
- Threads involved: also `cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan`.

## Rules

- **A node handler never blocks**: no IO, no sleeping, no waiting. Slow work goes to an `IoTask` or a thread and comes back through `NodeSender` → `on_async` (03, 07 §3).
- A module may depend only on those before it in `src/CMakeLists.txt`, and only the listed ones may link Qt; CMake enforces it.
- Errors are `std::expected`; exceptions do not leave a module.
- **Public contracts** are the patch format, protocol v5, the plugin ABI, the Python SDK, `hylib.toml`, the `hyd` CLI: do not change them without an ADR (`docs/internals/README.md`). New protocol variants go only at the end of an enumeration.
- Types `PascalCase`, functions `snake_case`, members `name_`. Warnings are errors. Comment only a "why" that is not obvious.
- Only LGPL Qt modules, no GPL libraries: the project is MIT.
- `docs/nodes.md`, `examples/help/`, `docs/INDEX.md` are generated (`make docs`, `make docs-index`): change their source, not them.

## A change is done when

1. it has a test, and `make check` passes;
2. the golden traces match (`ctest --preset dev -R hyd.golden`), or their change is meant and explained;
3. the section of `docs/internals/` that describes the behaviour is corrected in the same commit, then `make docs-index`;
4. after a change of a node's ports or description: `make docs`;
5. what a user sees differently is corrected in `docs/guide/` (`ctest --preset dev -R hyd.guide`).
