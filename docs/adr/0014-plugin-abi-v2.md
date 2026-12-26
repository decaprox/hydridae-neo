# ADR-0014: Plugin C ABI v2

- Status: accepted
- Date: 2026-12-02
- Related tasks: M8-01 (HYD-30), X-17, D7
- Replaces: the v1 layout of ADR-0010 (the security rules and "a plugin is code in the process" stay)

## Context

ABI v1 (ADR-0010) passes values as JSON text: arrays, waveforms, frames and bytes do not cross the
boundary ("cannot be stored"), every message is serialized and parsed. The API has no timers (a plugin starts
a thread of its own), an attribute cannot be applied to a live node without recreating it, a node's state is lost at any
edit, the library is not unloaded or reloaded. D7: a new ABI v2, v1 is dropped,
the C++ engine does not load Rust plugins. The choices made:

| Question | Decision |
|---|---|
| Values | a binary `HyValue`, no JSON |
| Extensibility | only the version number: any change of the layout is a new version, plugins are rebuilt |
| Ports | a JSON description from `create`, as in v1 |
| Life cycle | host timers, `on_attr`, `save_state`/`load_state`, unloading and hot reload |

## Decision

### Version
`HY_ABI_VERSION 2u`. The check is as in v1: first the export `hy_plugin_abi_version()`, then the field
`abi_version` of the description. There are no `struct_size` fields: the v2 layout is frozen, any change (adding
a field at the end included) is v3. A foreign version is refused:
``the plugin uses plugin ABI version N, this engine uses 2: rebuild it against the same hy_plugin.h``.

### Values: `HyValue`
A tag and a union; the number of a kind equals the variant number of `hy::Value` (02 §2, the order must not change),
the number of an array kind that of `Array::Kind`, the pixel format that of `PixelFormat`.

```c
typedef struct HyValue HyValue;
typedef struct { const HyValue* items; size_t len; } HyList;
typedef struct { const HyStr* keys; const HyValue* values; size_t len; } HyDict;   // keys are symbols, in ascending order of bytes
typedef struct { uint32_t kind; const void* data; size_t len; } HyArray;            // HY_ARRAY_F64..BOOL; len is in elements (a bool is a byte)
typedef struct { int64_t t0_ns; double dt; HyStr unit; HyArray samples; } HyWaveform;       // unit.len == 0 — no unit
typedef struct { int64_t t0_ns; double samplerate; const HyStr* channels; size_t channel_count;
                 uint32_t unit_size; const uint8_t* data; size_t len; } HyDigital;          // annotations are not passed
typedef struct { uint32_t width, height, stride, format; int64_t timestamp_ns; uint64_t frame;
                 const uint8_t* data; size_t len; } HyImage;
struct HyValue {
  uint32_t kind;                 // HY_BANG=0, BOOL, INT, FLOAT, QUANTITY, SYMBOL, STRING, LIST, DICT,
                                 // ARRAY, WAVEFORM, DIGITAL, IMAGE, BYTES, TIMESTAMP, ERROR=15
  union {
    bool b; int64_t i; double f;
    struct { double value; HyStr unit; } quantity;
    HyStr str;                   // SYMBOL, STRING, BYTES (ptr/len are bytes, not necessarily UTF-8)
    HyList list; HyDict dict; HyArray array;
    const HyWaveform* waveform; const HyDigital* digital; const HyImage* image;
    int64_t timestamp_ns;
    struct { HyStr message; HyStr source; } error;   // source.len == 0 — no source
  } u;
};
```

Ownership: **a value is borrowed for the time of the call**. Host → plugin (`on_input`, `on_attr`, `load_state`,
the arguments and attributes of `create`): the pointers look right into the buffers of `hy::Value`; arrays, frames and bytes
are read without copying; to keep them longer than the call, copy them. Plugin → host (`emit`, `emit_async`,
`save_state`): the host copies the value before the function returns, after that the plugin may free
its memory. An unknown kind from a plugin is the node error ``plugin sent a value of unknown kind N``, the value
does not go out. Annotations of `Digital` are not passed in v2 (lost both ways; see "Limitations").

### The host and the node type

```c
typedef struct HyHost {
  uint32_t abi_version;
  void* ctx;                                                                 // the first argument of the functions below
  void (*emit)(void* ctx, uint32_t outlet, const HyValue* v);
  void (*post)(void* ctx, HyStr text);
  void (*error)(void* ctx, HyStr text);
  void (*set_status)(void* ctx, HyStr text);
  uint64_t (*schedule)(void* ctx, uint64_t delay_ns, uint64_t token);        // -> on_timer(token); the timer's id
  void (*cancel)(void* ctx, uint64_t timer);
  bool (*emit_async)(void* ctx, uint32_t outlet, const HyValue* v);          // from any thread; false — the node/engine is gone
} HyHost;
typedef struct { void* instance; HyOwned ports_json; HyOwned error; } HyCreated;
typedef struct {
  HyStr name, category, description, args;
  void (*create)(const HyHost*, const HyValue* args, size_t nargs, const HyValue* attrs /* DICT */, HyCreated* out);
  void (*on_start)(void* instance);                                          // may be NULL
  void (*on_input)(void* instance, uint32_t inlet, const HyValue* v);
  void (*on_timer)(void* instance, uint64_t token);                          // NULL — no timers needed
  bool (*on_attr)(void* instance, HyStr name, const HyValue* v);             // NULL or false — the node is recreated
  void (*save_state)(void* instance, void* sink, void (*put)(void* sink, const HyValue* state));  // NULL — nothing to save
  void (*load_state)(void* instance, const HyValue* state);                  // NULL — the state is not accepted
  void (*destroy)(void* instance);
} HyNodeType;
typedef struct { uint32_t abi_version; HyStr name, version; size_t node_count; const HyNodeType* nodes;
                 void (*free_str)(HyOwned); } HyPluginInfo;
// exports: uint32_t hy_plugin_abi_version(void);   const HyPluginInfo* hy_plugin_describe(void);
```

- `HyStr`/`HyOwned`, `ports_json` (`{"inlets":[PortSpec…],"outlets":[…]}`, the format of 02 §3) and `error` from
  `create` are as in v1; the host gives a `HyOwned` back to `free_str`.
- There is one `HyHost` per instance and it lives until the end of `destroy`; `ctx` is the host's object bound to the node.
- **Threads** are as in v1: all calls into the plugin come from the scheduler thread, one at a time per node;
  `emit/post/error/set_status/schedule/cancel` only inside a call into the plugin and on its thread (outside a call they are
  ignored); `emit_async` from any thread between `on_start` and the end of `destroy` (delivered as a new cascade
  through `NodeSender`). A plugin stops its own threads in `destroy`.
- **Timers** are the engine's timers (`Ctx::schedule_in`): logical time, a virtual clock in tests; a timer
  is cancelled when the node is deleted or recreated.
- **`on_attr`** is `Node::on_attr`: `true` — applied in place, otherwise the node is recreated.
- **State**: see below; `save_state` calls `put` at most once.

### A node's state survives recreation (the engine, X-29)
`hy::Node` has two new methods: `std::optional<Value> save_state()` (empty by default) and
`void load_state(Ctx&, Value)`. When the engine **recreates** a node with the same type (`set_args`, `set_attr`
with `on_attr == false`, `apply_graph`, `recreate_nodes`, after a plugin is reloaded too), it takes
`save_state()` from the old instance before its `on_stop` and gives it to the new one's `load_state` before `on_start`. If the type
changed the state is not carried over. Loading a patch, deleting and adding a node do not carry the state over and
do not write it to the `.hyp`.

### Loading, unloading, hot reload
- The loader is `hy::plugin::Host` (for the scheduler thread): `load(path)` is `dlopen(RTLD_NOW | RTLD_LOCAL)` through
  `hy::sys::DynLib`, a version check, registration of the factories (the policy `Any`). A name taken by a type of **another**
  source is skipped with a message (as in v1).
- **Unloading by a counter.** Every factory and every instance hold a `shared_ptr` to the loaded library;
  `dlclose` happens when the last one goes (after `destroy` of the last node and the replacement of the factories). A plugin must
  stop its threads by the end of `destroy` (as in v1): otherwise unloading is unsafe, and that is the plugin's error.
- **Hot reload.** `Host` always opens **a temporary copy** of the file and deletes it right after `dlopen`:
  `dlopen` of the same path would return the old library, and overwriting a loaded `.so` in place (`cp`) crashes the process.
  `Host::reload_changed()` compares the file's modification time and size; it is called once a second by the
  same thread that reloads patch libraries (`hyd run`, `hyd serve`). A changed file
  is copied again, opened and checked; on an error
  the old version stays and the log gets ``plugin <path>: reload failed: …``. On success the plugin's factories are replaced
  (vanished types are removed, new ones added), all nodes of its types are recreated with the state carried over
  (`recreate_nodes`), and the old library is unloaded when its last instance goes.
- CLI: `--plugin FILE` (repeatable), `HYDRIDAE_PLUGINS=a.so:b.so`, `hyd libs` lists the plugins; without
  `HY_WITH_PLUGINS` the flag is ignored with a warning.

### The C++ SDK
The header `hy/plugin_sdk.hpp` (it depends on `hy_plugin.h` and `hy::core`): a node is a class with `create` and
the optional `on_start`, `on_input`, `on_timer`, `on_attr`, `save_state`, `load_state`; by the presence of the methods the SDK
fills `HyNodeType` (missing ones are `NULL`) and converts `HyValue` ⇄ `hy::Value`. Every exported function
catches `catch (...)` → a node error. The macro is `HY_EXPORT_PLUGIN(name, version, (Type, "name", "category", "description", "args")…)`.

### Building a plugin
- A plugin is built with **`-fno-gnu-unique`**: `STB_GNU_UNIQUE` symbols (static variables of templates and
  inline functions, produced by GCC) make glibc never unload the library: neither unloading nor reloading works.
- A plugin contains **its own copy of `hy::core`** (`hy_plugin_core`: PIC, `-fvisibility=hidden`, `HY_CORE_IN_PLUGIN`):
  its symbol table is destroyed on unloading, otherwise every reload would leave the old table behind.
  Values cross the boundary only as `HyValue`, so the two copies of the core never meet.
- Only `hy_plugin_*` are visible outside (`--exclude-libs,ALL`, `-Bsymbolic`). The CMake function is `hy_add_plugin`.

## Rejected alternatives
- **JSON, as in v1**: arrays and frames do not pass; parsing at every message.
- **`struct_size` for extension without rebuilding**: a strict version means fewer branches in the host, and
  plugins are built together with the engine anyway.
- **A static table of ports**: ports could not depend on arguments (`pack 3`).
- **Passing the ownership of buffers (zero-copy both ways)**: reference counters across the boundary complicate the ABI;
  towards the plugin there are no copies anyway, back there is one. Return to it if video from plugins is needed.
- **Never unloading (v1)**: incompatible with hot reload.

## Limitations
- Annotations of `Digital` are not passed. The order of dictionary keys is by bytes, as in `hy::Value`.
- A plugin is executable code without a sandbox (ADR-0010, "Security"). A plugin that did not stop its threads in
  `destroy` crashes on unloading together with the process: reloading trusts the plugin.
- The artifact is built for each architecture (x86_64, aarch64).

## Consequences
- `+` Plugins process signals, arrays and frames without JSON; timers without threads of their own; editing attributes and
  reloading a `.so` do not reset a node's state.
- `+` Carrying the state over on recreation is a common mechanism of the engine that built-in nodes can use too.
- `−` Any change of the layout is a new version and all plugins are rebuilt.
- `−` Unloading relies on the plugin's discipline with threads.
