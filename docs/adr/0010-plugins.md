# ADR-0010: Plugins: shared libraries with a stable C ABI

- Status: accepted
- Date: 2026-11-29
- Related tasks: H-805, Q5
- See also: ADR-0005 (Python nodes)

## Context

Q5: nodes in Rust are first in the tree (cargo features), then `cdylib` plugins. A
plugin needs an interface that survives a change of the compiler and of crate versions: Rust has no stable ABI,
so `dyn Node` across a library boundary is unacceptable.

## Decision

### ABI v1 (`hy-plugin-api::abi`)
Only `#[repr(C)]`: pointers, integers, function pointers. The version `ABI_VERSION` is checked before anything
else (`hy_plugin_abi_version()` and the field of the description); a foreign version is refused with a clear message.

The library exports:
- `hy_plugin_abi_version() -> u32`;
- `hy_plugin_describe() -> *const HyPluginInfo`: the name, the version, a table of node types (`HyNodeType`: name,
  category, description, syntax of arguments, the functions `create`, `on_start`, `on_input`, `destroy`) and `free_str`.

The rules:
- **Values are JSON text** (`null` is bang, strings come as symbols). Rust layouts do not cross the boundary.
- **Memory is freed by whoever allocated it**: the plugin's strings (ports, error) are given back by the host to the plugin's
  `free_str`; the host's strings are only read by the plugin during the call.
- **Threads:** all calls into the plugin come from the scheduler thread, one at a time per node. A plugin starts its own threads and
  sends values through `emit_async` (thread-safe, between `on_start` and the end of `destroy`). The threads must
  stop in `destroy`.
- The host gives the node a `HyHost`: `emit`, `post`, `error`, `set_status` (during a call, on the calling thread; the result
  is delivered after the return, in the order of the calls) and `emit_async`.
- **A panic does not cross the boundary**: the SDK catches it (`catch_unwind`) and turns it into a node error; the engine and the other
  nodes keep working.

### The SDK for authors (`hy_plugin_api::sdk`)
The trait `PluginNode` (`create` returns the node and its ports, `on_start`, `on_input`) and the macro `export_plugin!`
that generates the table and the exported functions. A plugin crate is `crate-type = ["cdylib"]`; the example is
`crates/hy-plugin-example` (`example.scale`, `example.ticker` with a thread, `example.panics`).

### The loader (`hy_plugin_api::host`, the feature `host`)
`host::load(registry, path)` opens the library (`libloading`), checks the ABI, registers the types as factories in
the registry. A plugin's nodes are ordinary nodes with the policy `any`: every input reaches the plugin, hot/cold is its own business.
A name taken by another type is skipped and reported. The library is **never unloaded**: unloading code that
may still have threads and destructors is unsafe.

`hyd --plugin FILE` (repeatable), `HYDRIDAE_PLUGINS=a.so:b.so`; `hyd libs` lists what is loaded; a build without
the feature `plugins` ignores the flag with a warning.

### `unsafe`
The crate `hy-plugin-api` is an FFI crate: `#![allow(unsafe_code)]` (the rest of the workspace forbids it), every block has a `// SAFETY:`.

## Security
**A plugin is executable code in the engine's process, without a sandbox.** It can do everything the process `hyd` can. Load
only your own or verified plugins. There is no sandbox.

## Limitations
- Only "flat" values: numbers, bool, symbols, strings, lists, dictionaries, bang. Arrays, waveforms and frames do not go through
  JSON (`to_json` does not accept them): large data need another way (shared memory is a separate decision).
- A string from a plugin comes as a symbol (the JSON boundary), a floating-point number without a fraction as an integer.
- No hot reload of plugins (see above), no timers in the API: a thread of the plugin + `emit_async`.
- The ABI is the same on all platforms, but the library has to be built for each (x86_64 and aarch64 separately): the artifact is not portable.
  A portable and safe variant is WASM.

## Consequences
- `+` Nodes in Rust outside the tree, with a build cycle of their own; a stable interface, a version check, isolated panics.
- `+` The scheme of values matches the patch format and the protocol, so later the same contract fits WASM.
- `−` JSON for every message: expensive for a stream of messages at kilohertz rates; enough for the control of
  instruments (device nodes stay in the tree).
- `−` No protection from a malicious plugin.
