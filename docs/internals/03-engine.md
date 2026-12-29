# 03. The engine: `hy::engine`

The code is `src/engine`, the CLI is `src/hyd`; the decisions are ADR-0002 and ADR-0009. The module has no Qt and no network; everything is called from the scheduler thread (rule T1) except
`EngineHandle` and `NodeSender`.

Sections: 1 the node API · 2 `Ctx` · 3 registry · 4 time and the queue · 5 cascade · 6 run loops · 7 loading and installing ·
8 live edits · 9 widgets and taps · 10 subpatches · 11 buses and variables · 12 libraries · 13 the `hyd` CLI · 14 reference generation ·
15 the test harness · 16 metrics.

## 1. The node API

```cpp
using AsyncMsg = std::unique_ptr<AsyncPayload>;           // struct AsyncPayload { virtual ~AsyncPayload() = default; };

class Node {                                              // lives on the scheduler thread
 public:
  virtual ~Node() = default;
  virtual void on_start(Ctx&) {}                          // after creation and connection (and after a patch is loaded)
  virtual void on_input(Ctx& ctx, std::size_t inlet, Value v) {      // by default: slot + policy
    if (ctx.accept(inlet, std::move(v))) fire(ctx, inlet);
  }
  virtual void fire(Ctx&, std::size_t /*inlet*/) {}       // the policy said "compute"
  virtual void on_timer(Ctx&, std::uint64_t /*token*/) {}
  virtual void on_async(Ctx&, AsyncMsg) {}                // a message from an IoTask/thread (NodeSender)
  virtual void on_named(Ctx&, std::string_view /*bus*/, Value) {}   // a value over a bus (send/receive)
  virtual bool on_attr(Ctx&, std::string_view, const Value&) { return false; }  // true — applied in place
  virtual void on_stop() {}                               // before destruction
  virtual void on_ui(Ctx&, Value) {}                      // the user touched the widget
  virtual std::optional<Value> ui_state() { return std::nullopt; }  // called outside callbacks, ≤ once per client frame
};
```

The rules (**MUST**): handlers do not block and do no IO; errors go through `ctx.error`; the values given to `on_input`
have already passed the port's `PortType::coerce`; a `Node` is not copyable; an exception from any method is caught by the engine
(T7) and becomes a node error with the text of `what()`.

```cpp
struct Subpatch { std::shared_ptr<const Graph> graph; std::size_t copies = 1; bool select = false; };

struct Instance {                                         // what a factory returns
  std::unique_ptr<Node> node;
  Ports ports;
  Policy policy = Policy::HotCold;
  std::optional<std::string> widget;                      // "slider", "chart", … — for widget nodes
  std::optional<Subpatch> subpatch;                       // for proxies
};

class NodeFactory { public:
  virtual const NodeDoc& doc() const = 0;
  virtual std::expected<Instance, std::string> create(std::span<const Value> args, const Attrs& attrs) const = 0; };
```

Ports may depend on the arguments (`pack 0 0 0`, `unpack`, `trigger`, `route`, `select`, `menu`, `radio`, `gate`, `chart`, …): the factory
returns the `Instance` together with its `ports`. A proxy without logic of its own is `Proxy : Node {}` (it does nothing).

## 2. `Ctx`: what a node may do

Every method is valid only inside the callback.

| Method | Semantics |
|---|---|
| `node_id()` | the node's id (for hidden nodes — id ≥ `0x8000_0000`) |
| `now()` | the logical time of the cascade (`Time`, ns since the start) |
| `wall_time()` | `Timestamp` = `wall_base + now` |
| `ports()` | the ports of this node |
| `input(i)`, `input_f64(i)` | the last value of inlet `i` (its slot), `nullopt` if none has come yet |
| `set_input(i, v)` | put a value into the slot without firing (initial values from the arguments) |
| `accept(i, v)` | put `v` into slot `i`, mark it fresh; return whether `fire` should be called (see below) |
| `emit(outlet, v)` | add a value to an outlet; it is delivered after the callback returns |
| `send_bus(name, v)` | add a value to a bus (for its listeners); ordered together with `emit` |
| `listen(name)` / `unlisten(name)` | subscribe to a bus; lasts until the node is deleted/recreated |
| `var(name)` / `set_var(name, v)` | a shared variable (the `value` node); lives until a new patch is loaded |
| `schedule_at(t, token)` / `schedule_in(d, token)` | a timer → `on_timer(token)` as the start of a new cascade; the past is clamped to `now`; returns a `TimerId` |
| `cancel(timer)` | cancels a timer |
| `post(text)` | a line in the engine's log (`EngineEvent::Log` with this node) |
| `error(msg)` | mark the node with an error; **the same text in a row is reported once** |
| `clear_error()` | clear the error (the event `NodeOk`, if there was one) |
| `set_status(text)` | a short status under the node; the same text — no event; `""` clears it |
| `ui_changed()` | mark the widget's state as changed |
| `sender()` | a `NodeSender` — a thread-safe handle (id, generation, inbox) |
| `spawn(unique_ptr<IoTask>)` | start an IO task in the `IoRuntime`; it is cancelled when the node is deleted; without a runtime — `error("engine has no async runtime")` and `false` |

`accept(i, v)`: if `i` is out of range — `false`. Otherwise slot ← `v`, `fresh[i] = true`, then by the policy:

- `Any` → `true`;
- `HotCold` → `ports.inlets[i].hot`;
- `AllReady` → if **all** inlets are `fresh`, reset every `fresh` and return `true`; otherwise `false`.

`NodeSender::send(unique_ptr<AsyncPayload>)` → `false` if the engine is destroyed. The message reaches `on_async` in a new cascade if the
node is alive and its `generation` has not changed (otherwise it is dropped silently).

## 3. Registry

```cpp
class Registry {
 public:
  void register_factory(std::shared_ptr<const NodeFactory>);   // under its name and every alias; a later one overrides an earlier one
  void add(NodeDoc doc, std::function<std::expected<Instance,std::string>(span<const Value>, const Attrs&)> create);
  std::shared_ptr<const NodeFactory> get(std::string_view name) const;     // by name or alias
  void remove(std::string_view name);                                      // and every alias of this factory
  std::vector<const NodeDoc*> docs() const;                                // every type once, by name
  auto names() const;                                                      // all names and aliases (autocompletion)
};
```

A node type is an arbitrary string (`+`, `array.fft`, `lib/abs`, `__probe`). Types that start with `__` are internal: they are not shown to clients.

## 4. Time and the event queue

- `Time` is `uint64` nanoseconds since the engine started; it never decreases. `Time::from_millis`, `from_duration`, `as_millis_f64`,
  saturating arithmetic. `millis(double ms)` → `duration` (negative and non-finite → 0).
- The queue is a min-heap by the key `(time, seq)`; `seq` is a global counter from 1; events of one time go in the order they were queued (FIFO).
- Entries: `Timer{node, generation, token, id}` and `Deliver{to: PortRef, value}`. `TimerId` = the entry's `seq`.
- `timer(time, …)` and `deliver(time, …)` clamp `time` from below to `now`.
- Cancelling a timer uses the set `cancelled`; a cancelled entry is dropped lazily when it is taken (`peek_time`).
- `wall_time(now) = wall_base + now`, where `wall_base = Timestamp::now()` at the moment the scheduler is created.

Clocks: `ClockMode::Real` (logical time follows `steady_clock`) and `ClockMode::Virtual` (only `run_until`/`advance` move the time).

An **external event** gets a logical time equal to the real one at the moment it is taken from the inbox, but not less than the current `now`
(`now = max(now, real_now)`); in virtual mode `now` does not change when the inbox is read.

## 5. Cascade (the normative algorithm)

State: `routes: map<PortRef, vector<PortRef>>` (outlet → targets in fan-out order), `slots: map<NodeId, Slot>`, `buses`, `vars`, `stack`.

```
cascade(origin, emits):                 # emits — the result of a callback of the node origin
    stack.clear()
    push_emits(origin, emits, stack)
    run_stack(stack)

push_emits(from, emits, stack):
    base = len(stack)
    for e in emits:                                      # in the order of the ctx.emit / ctx.send_bus calls
        if e is Out(outlet, v):
            if outlet >= n_outlets(from): error(from, "internal: emit to nonexistent outlet {outlet}"); continue
            port = (from, outlet)
            for tap in taps[port]: tap_values[tap] = v   # taps of client subscriptions: the last value
            for t in routes[port]: stack.push(Port(t, v))
        elif e is Bus(name, v):
            for node in buses[name] (by ascending id): stack.push(Bus(node, name, v))
    reverse(stack[base:])                                # so that the first emitted/first connected is on top

run_stack(stack):
    metrics.cascades += 1; deliveries = 0
    while stack not empty:
        d = stack.pop(); deliveries += 1
        if deliveries > limits.max_deliveries or len(stack) >= limits.max_stack:
            metrics.aborted_cascades += 1
            error(d.node, "cascade aborted after {deliveries} deliveries (stack {len(stack)}): feedback loop?")
            stack.clear(); break
        if d is Port(to, v) and (targets := redirect(to)) is not None:      # a proxy's inlet → inlet nodes inside
            for t in reversed(targets): stack.push(Port(t, v)); continue
        (node, emits) = d is Port ? (to.node, deliver(to, v)) : (d.node, invoke(d.node, on_named(name, v)))
        push_emits(node, emits, stack)
        metrics.max_stack = max(metrics.max_stack, len(stack))
    metrics.deliveries += deliveries

deliver(to, v):
    spec = slot(to.node).ports.inlets[to.port]            # no such port: error("no inlet N"), no call
    coerce v to spec.ty                                    # a type error: error(to.node, "inlet {i} `{name}` expects {expected}, got {actual}")
    return invoke(to.node, on_input(inlet, v'))            # no call on an error; the cascade goes on
```

Properties that **MUST** hold (from ADR-0002):

1. Depth-first order: every delivery is processed together with its whole subtree before the next one starts.
2. The order of emitted values is the order of `emit`; the order of the targets of one outlet is by the connections' `order`.
3. No re-entrance: a node's handler is not called until it has returned; feedback into the same node is delivered after the return.
4. All messages of one cascade have one logical time.
5. Default limits: `max_deliveries = 100 000`, `max_stack = 10 000`.
6. A node without a slot (deleted during the cascade) is skipped silently.

`invoke(id, f)` creates a `Ctx` on the node, calls `f(node, ctx)` under `try/catch` (T7) and returns the accumulated `Emit`s.

## 6. Run loops

```cpp
void run_until(Time t);                       // virtual clock: no sleeping
void advance(std::chrono::nanoseconds d);     // run_until(now + d)
std::optional<Time> next_event_time();        // the time of the nearest live event (cancelled timers are dropped); `hyd trace` steps by it
void set_wall_base(Timestamp base);           // the wall time of logical time zero ("now" by default); for reproducible traces
void run_realtime(const std::atomic<bool>& stop, std::function<void(std::vector<EngineEvent>)> on_events);
```

`run_until(t)`: repeat { `drain_inbox()`; take an event with a time ≤ `t` from the queue; `now = max(now, event.time)`; `dispatch` } while there
are any; then `now = max(now, t)`.

`dispatch`: `Timer` — if the node has the same `generation`, call `on_timer(token)` and run the cascade; `Deliver` — a cascade from the delivery.

`run_realtime`: until `stop`:
1. `real = real_now()`; for every event with a time ≤ `real`: `late = real_now() − event.time` (saturating) → `metrics.lateness.record(late)`;
   `now = max(now, event.time)`; `dispatch`.
2. `drain_inbox()`; if there are engine events — hand them over with `on_events(drain_events())`.
3. `wait = min(peek_time − real_now (or max_idle), max_idle)`. If `wait > spin` — wait `wait − spin` on the inbox's `condition_variable`;
   when a message arrives: `now = max(now, real_now)`, process it. Otherwise, if `wait > 0` — wait actively (`yield`) until the deadline.
4. On exit — hand over the accumulated events.
   Defaults: `spin = 50 µs`, `max_idle = 50 ms` (so that `stop` is checked). On Linux the scheduler thread sets `prctl(PR_SET_TIMERSLACK, 1)` for itself on entry: a timed wait wakes with microsecond accuracy instead of the kernel's 50 µs slack, so a short `spin` is enough. At 300 µs `metro 1` kept ≈ 30 % of a core busy just waiting (measured 2026-12-03: `hyd run` 32 % → 8 %; `hy-bench metro-jitter`: the mean lateness is < 1 µs as before, none > 500 µs; rare peaks of 150–490 µs became more frequent).

`drain_inbox` processes every message of the `InboxMsg` queue:
- `Async{node, generation, msg}` → if the `generation` matches: `on_async` and a cascade;
- `Send{to, value}` → a cascade from a delivery to the port;
- `Call(move_only_function<void(Engine&)>)` → run it between cascades (graph edits, the hub, subscriptions).

`EngineHandle` (thread-safe, copyable): `send(PortRef, Value) -> bool`, `call(fn) -> bool`.

## 7. Loading, installing, stubs

`LoadReport load(Patch)`: stop every slot (`on_stop`, cancel tasks), clear `buses`, `vars`, hidden nodes, `pending_start`; keep the patch; for every node
`install(def)` (problems are collected as `"{id}: {problem}"`, where `id` is printed as `#N`); connections to non-existent ports are **removed** with
the message `dropped connection {from.node}:{from.port} → {to.node}:{to.port} (no such port)` (in `{…}` an id is printed as `#N`); rebuild the routes;
`start_nodes(every id)`. Problems are not fatal.

`install(def)`:
1. Proxies: the type `p` → `Instance{Proxy, ports(sub), subpatch{sub, 1, false}}`; the type `clone` — section 10.2. Otherwise — `registry.get(def.ty)->create(args, attrs)`.
2. A factory error → a **stub** + the problem ``cannot create `{def.text()}`: {e}``; an unknown type → a stub + ``unknown node type `{ty}` ``.
   A stub is a node with the policy `Any` that does nothing; the number of its inlets and outlets is derived from the connections (`max(port)+1` over the document's and the hidden connections),
   the ports are `0,1,…` of type `Any`, hot. `args`/`attrs` are kept in the document and written back unchanged.
3. `@policy` in the attributes (`hot_cold|all_ready|any`) overrides the policy; a wrong value is the problem ``invalid @policy `{v}` ``.
4. `install_instance`: a new `generation` (a global counter that wraps); a widget node gets into `ui_dirty`; a creation error is the event `NodeError`;
   replacing the previous slot: remove its buses (`unlisten_all`), if the previous one had an error and the new one has not — the event `NodeOk`; the previous one is stopped with `stop()` (`on_stop` + cancelling tasks).
5. If the instance has a `subpatch` — `expand` (section 10); otherwise the node's hidden children are removed.

`start_nodes(ids)`: merge `ids` and `pending_start` without repeats; **first** call `on_start` of all of them, **then** run the cascade of each
(so that no node gets data before its start; an example is `metro @autostart` on loading).

## 8. Live edits (between cascades)

| Method | Behaviour |
|---|---|
| `add_node(def)` | the id comes from the graph; `install`; `start_node`; returns the id |
| `add_node_text(text, pos)` | `parse_box` → `NodeDef` → `add_node` (a text error is `EngineError::Text`) |
| `add_instance(def, instance)` | a node with a ready instance (probes, built-in nodes) |
| `remove_node(id)` | remove from the graph, the hidden children, `forget(id)`, the slot (`stop`), rebuild the routes; returns the `NodeDef` |
| `connect(from, to)` | `check_ports` (otherwise `no node #N` / `node #N has no outlet P` / `node #N has no inlet P`), `Graph::connect`, rebuild the routes |
| `disconnect`, `reorder(from, to, index)`, `move_node(id, pos)` | direct wrappers around the graph (+ rebuilding the routes) |
| `set_args(id, args)` | replace the arguments, `recreate(id)`; returns the dropped connections |
| `set_attr(id, name, value)` | write to the graph; `policy` — apply at once (a wrong value → an error on the node); otherwise `on_attr`; not handled → `recreate` |
| `recreate(id)` | `install` from the current definition; remove the connections whose ports are gone; rebuild the routes; `start_node` |
| `apply_graph(target)` | see below |
| `set_meta(meta, panel)` | replace the metadata without touching nodes |
| `recreate_nodes(pred)` | recreate the nodes (hidden ones too) that match the predicate (reloading libraries); return the ids |

**`apply_graph(target) -> vector<string>`** brings the running patch to the target graph with minimal changes; undo/redo,
paste and every client edit stand on it:
1. Remove the nodes that are not in `target` (`remove_node`).
2. For every node of `target`: not in the running one — insert it with the same id (`insert_node`) and add it to `to_start`; present — compare: if
   `ty`, `args` or `sub` changed — replace the definition and add it to `to_start` (recreate); if only `attrs` changed — replace the definition and remember `(id, old, new)` in `attr_changes`; otherwise
   just replace the definition (position, panel).
3. **Before** installing nodes, bring the connections to the target: remove the extra ones, set `order` on the existing ones, add the missing ones (stubs derive their ports from them).
4. `install` for `to_start` (problems → `"{id}: {problem}"`).
5. Remove connections to non-existent ports (the problem `dropped connection … (no such port)`), rebuild the routes.
6. For every one of `attr_changes`: `apply_attrs(id, old, new)`; if it returned `false` — `install` again and add to `to_start`.
7. `start_nodes(to_start)`; return the problems.

Untouched nodes **keep their state** (counters, metronomes); this is mandatory.

`apply_attrs(id, old, new) -> bool`: if `old` has a key that `new` has not (except `size`) → `false` ("recreate with the defaults"). Otherwise for
every changed attribute (except `size`, which is never passed to the node): `policy` — apply to the slot (a wrong one — `false`); the others —
`on_attr`, then the cascade of what it emitted; `false` from the node → `false`.

## 9. Widgets and taps

- `ui_input(id, value)` → `on_ui` + a cascade. `ui_state(id)` → `Node::ui_state()`. `take_ui_updates()` → the states of the nodes in `ui_dirty` (the set is cleared).
  `all_ui_states()` — the states of every widget node (a new client). A widget node gets into `ui_dirty` when it is installed.
- `tap(outlet) -> TapId`: an observer of an outlet. For a proxy it is registered on `emission_ports` (section 10). `take_tap_values()` gives the last value of every
  tap that has seen a value since the previous call. `untap(id)`.
- Engine events: `Log{node?, text}`, `NodeError{node, message}`, `NodeOk{node}`, `NodeStatus{node, status?}`; `drain_events()` passes them through
  `propagate` (errors of hidden nodes rise to the root instance).

## 10. Subpatches, abstractions, `clone`

Normative: ADR-0009. Constants: `HIDDEN_BASE = 0x8000_0000`, `MAX_DEPTH = 16`, `MAX_COPIES = 256`.

### 10.1. Proxies and hidden nodes

- A proxy has the ports of the nested graph (`ports(sub)`) and is **not executed**. The nodes of the nested graph are installed in the engine as **hidden nodes** with ids from
  `HIDDEN_BASE` up; the graph's connections go into `hidden.conns[owner]` with engine ids.
- `Hidden`: `ids: map<(owner, copy, local) → engine id>`, `info` (the inverse), `instances: map<(owner, copy) → #0>` (the counter of `#0` starts at 1),
  `defs` (the definition a node was installed with), `children[owner]`, `conns[owner]`, `next_id`, `next_instance`.
  **The id of a hidden node is stable** while the owning instance is alive (even if the nodes around it are edited); `forget(owner)` frees it on final removal.
- `rebuild_routes`: take all connections of the document and all hidden ones, sort by `(from, order, to)`; for every `c` and every `p` of
  `emission_ports(c.from)` add `c.to` to `routes[p]`.
- `emission_ports(p)`: if `p.node` is a proxy and it has the outlet `p.port` → ports 0 of all matching `outlet` nodes inside (over the copies); otherwise `{p}`.
  So a connection that leaves a proxy really starts at the `outlet` inside: the message crosses the boundary **without scheduling**.
- `redirect(to)`: if `to.node` is a proxy: `k = to.port − offset` (if negative — do not redirect: it is `clone`'s own inlet `target`);
  `per_copy = links.inlets[k]`; with `select` (clone) `slot.inputs[0]` is taken as `to_i64_lossy`: a value ≥ 1 chooses the copy `s−1` (if it exists),
  otherwise all copies. Returns ports 0 of the corresponding `inlet` nodes (the first copy first). The `inlet`/`outlet` nodes themselves just pass the input to the output.
- The numbers of a proxy's inlets/outlets come from `interface(sub)` (left to right by `pos.x`, then by id).

### 10.2. Expanding an instance (`expand`)

1. If `depth(owner) ≥ MAX_DEPTH` — remove the children, the error `nested more than 16 levels deep: is the abstraction recursive?`.
2. Argument substitution (`Subst`) is needed for everything except `p` (`p` has no arguments of its own, it shares the substitution of the enclosing abstraction: nested
   `p`s get an already substituted graph through `subst_graph`). Arguments: for `clone` — `args[2..]`, otherwise `args`.
3. For every copy `copy ∈ [0, copies)`: `#0 = hidden.instance(owner, copy)`, `#i = copy+1`, `#n = copies`; every node of the graph → a `NodeDef` with a hidden id, `panel = nullopt`,
   substituted `args`/`attrs`/`sub`; the connections are rewritten to hidden ids, `order` is kept.
4. `reconcile(owner, desired, conns)`: stop the children that are gone (`drop_node`, recursively); `children[owner] = ids`; `conns[owner] = conns` — **before**
   installing (stubs derive their ports from them); every node: if there is a slot and the saved definition is equal (`ty`, `args`, `attrs`, `sub`) — **do not touch it** (the state is kept),
   otherwise `install` and `pending_start`; problems have the form `inside, node #L: …`. Then drop the inner connections to non-existent ports (the problem
   `dropped N inner connection(s): no such port`).
5. Missing arguments: the problem `argument #1, #2 not given (read as 0)`.
6. Compute `links_for(owner, subpatch)` and rebuild the routes. Problems go into the instance's error (its box shows `inside: …`).

`clone <count> <abstraction> [args…]`: `count ∈ 1..=256`, otherwise ``clone <count 1..256> <abstraction> [args…]``; the abstraction's name is required; the abstraction's factory
is looked up in the registry (``unknown abstraction `{name}` ``; not an abstraction — ``` `{name}` is not an abstraction ```). Ports: the first inlet is `target` (`Int`, cold, "0: every copy, k: only copy k"),
then the abstraction's inlets; the outlets are the abstraction's outlets (merged over the copies).

### 10.3. Errors and scopes (for clients)

- `propagate(events)`: the error of a hidden node `NodeError(h, m)` produces an additional `NodeError(root, "inside: m")` on the root instance (if the text differs);
  `NodeOk(h)` clears `inside:` from the root when no errors are left inside.
- `local_path(id)`: `[id]` for a node of the document; `[p, inner]` for a node inside `p` (copy 0); `nullopt` for other copies. `visible_id(owner, local)`: the engine id of the node `local` of the graph owned by
  `owner` (copy 0); `owner_of(id)` — who holds a hidden node. Clients see **engine ids**; the hub translates to local ones only for edits.

## 11. Buses and variables

- `send name` → `ctx.send_bus(name, v)` to every `receive name` (`buses[name]` is a set ordered by id), without a wire. Delivery is ordered together with the callback's `emit`s, then the listeners by ascending id.
- The bus name is an argument or comes to the right inlet; `receive` listens and emits what it got on outlet 0.
- `value name` is a shared variable: `bang` reads it (emits the value, `0` if not set), anything else writes it without emitting. Variables and buses are cleared by `load`.
- Local names use `#0` inside an abstraction (`send #0-level`).
- Recreating a node removes all its bus subscriptions.

## 12. Abstraction libraries

Normative: ADR-0009.

- **Search paths**: `--lib DIR` (repeatable), `HYDRIDAE_LIB_PATH` (separated by `:`), by default `./libs` if it exists.
- In a search directory: `name.hyp` → the abstraction `name`; a subdirectory without a manifest → a namespace (`dir/name`); a subdirectory with `hylib.toml` → a **library**, types `<library name>/<path without .hyp>`.
  `.hyp` files are taken recursively and sorted; files whose name starts with `_` are private and skipped.
- **`hylib.toml`**: the fields `name` (the directory name by default), `version` (`0.0.0` by default), `description`, `requires = ["name requirement", …]`; unknown fields are an error.
  An entry of `requires`: the name is up to the first space, the rest is the requirement (empty = `*`).
- **Versions**: `major.minor.patch`, missing parts are 0, a suffix after `-`/`+` is ignored; a non-number is the error ``` `{s}` is not a version ```.
- **Requirements**: comparators separated by commas (all must hold): `>=`, `>`, `<=`, `<`, `=`, `^` (compatible: `^1.2` → `>=1.2.0 <2.0.0`; `^0.2` → `>=0.2.0 <0.3.0`; `^0.0.3` → `>=0.0.3 <0.0.4`),
  `~` (`~1.2` → `>=1.2.0 <1.3.0`), `*` (any); a bare `1.2` = `^1.2`.
- **Resolution** (`resolve`): one name in two places — the first wins (the second is disabled: ``another library `X` earlier in the search path shadows it``); unmet requirements disable the library
  with a reason (``requires `dep req`, which is not installed``, ``requires `dep`, which is not loaded``, ``requires `dep req`, found version V``), repeated while there are changes; cycles — disable the members
  (``is part of a dependency cycle``, the common problem ``libraries require each other: a, b``). The rest is loaded.
- A name taken by a built-in node is **not overridden** (a warning).
- An abstraction is a factory that creates a proxy with the file's graph (`meta.args` is the argument syntax for the palette); its `NodeDoc`: the category is the library name or `abstraction`,
  the description is `meta.description` (empty → `abstraction from <file path>`). An unreadable file is the problem `{path}: {error}` and the name is not registered; a repeated name —
  ``{path}: `{name}` is already defined by an earlier file``; taken by a built-in node — ``{path}: `{name}` is the name of an existing node type and is skipped``;
  a disabled library — ``library `{name}` is not loaded: {reason}``.
- **Hot reload**: a "signature" (mtime of every `.hyp` and manifest) is polled once a second; on a change — scan again, register the changed ones again, `recreate_nodes` for the instances
  (nested ones too), the ones that disappeared become stubs; the hub sends `NodeTypes` and a fresh snapshot.
- `hyd libs` prints the libraries found, the abstractions, the disabled ones (with the reason) and the loaded plugins.

## 13. The `hyd` CLI

Global flags: `--lib DIR` (repeatable), `--plugin FILE` (repeatable; `HYDRIDAE_PLUGINS=a.so:b.so`).
Real time of `run` and `serve` (X-47, [01 §2](01-architecture.md)): `--rt auto|on|off` (`HYD_RT`), `--rt-prio N`, `--rt-cpu N`, `--mlock` / `--no-mlock`; a wrong value is exit code 2 (`error: --rt: expected off, auto or on, got 'x'`), a refusal by the system is a warning. `serve` logs `realtime: scheduler thread SCHED_FIFO 49, memory locked (PREEMPT_RT kernel 6.18…)` or `realtime: off (not a PREEMPT_RT kernel; --rt on to force it)`; `run --stats` prints the same line after the metrics.

| Command | Behaviour |
|---|---|
| `run PATCH [--duration S] [--stats]` | load; warnings `warning: …` to stderr; `ClockMode::Real`; the `print` log goes to stdout line by line; a node error — stderr `error #N: msg`; a status — stderr `status #N: s`; Ctrl-C or `--duration` stop it; `--stats` — metrics to stderr |
| `serve [PATCH] [--listen ADDR] [--root DIR] [--token T/HYD_TOKEN] [--trust NETS/HYD_TRUST] [--fresh] [--session FILE] [--viewers-control]` | the engine + the session server; by default `127.0.0.1:7477`, `--root .`; warnings: outside `--root`; no token on a non-loopback address: `warning: listening on {addr} without a token: anyone in the network can edit`; the line `hyd {version} listening on ws://{addr} (root {root})` to stderr |
| `check PATCH` | load on the virtual clock; problems line by line `{path}: {problem}`; otherwise `{path}: ok ({n} nodes, {m} connections)`; exit code 1 if there were problems |
| `fmt PATCH [--check]` | write the canonical form; `{path}: rewritten`; with `--check` — `{path}: not canonical` and exit code 1 |
| `docs [--out F] [--patches DIR]` | the Markdown reference and a help patch for every node |
| `libs` | see above |
| `list-nodes [--category C]` | by category, `[cat]`, then `  name (aliases) syntax` and, indented by 6 spaces, the description |

**The `hyd serve` session** (X-46, 2026-12-06). The engine keeps a copy of its session, `SavedSession` (`hy::hub`, JSON `{"format":"hydridae.session", "boot", "path", "dirty", "patch": "<patch text>", "widgets": [{"node":[id…],"value":V}…]}`): the document with its unsaved edits, its path, the values of the input widgets (as in a preset, 02 §7.1) and `boot` — `/proc/sys/kernel/random/boot_id` at the time of writing. The file is `--session FILE`, otherwise `$XDG_STATE_HOME/hydridae/session-<FNV-1a(canonical root + "|" + listen)>.json` (`~/.local/state` if the variable is empty; for the service — the home of `HYD_USER`). It is written every 3 s if it changed (the engine thread builds the text, the Qt thread writes it) and on shutdown (after the engine thread has stopped); the write is atomic: a temporary file, `fsync`, `rename`, `fsync` of the directory, so a power cut leaves the old copy or the new one. **On start** (without `--fresh`) the copy, if there is one, is taken **instead of `PATCH`**: a document with unsaved edits comes from the copy, a saved one from its own file again (it may have changed); widget values — **only if `boot` is the same** (the service was restarted), and they are only shown (`Engine::ui_restore`: `on_ui`, what the node emits is dropped, so motors and heaters do not switch on by themselves); after the machine rebooted the widgets start from their initial values. The log line: `session resumed from <file>: <path> [, unsaved edits], widget values restored | the machine rebooted: widgets from their initial values`; a copy that cannot be read — `session not resumed (…): <reason>` and a start with `PATCH`. Tests that start `hyd serve` give `--fresh` and their own `XDG_STATE_HOME`.

Exit codes: 0 — success; 1 — `check`/`fmt --check` found a problem; 2 — a run-time error (`error: …` on stderr). Do not change the message
texts without need: scripts rely on them.

## 14. Reference generation (`hy::engine::docs`)

It reproduces `docs/nodes.md` and `examples/help/*.hyp` **without a diff** (CI `docs-in-sync`). The algorithm (`src/engine/docs.cpp`):

- `describe(reg, doc)`: create an instance with empty arguments; if that fails — with sample ones (one `Int(1)` for every required `<…>` outside `[...]`); the instance's ports go into the reference; if it was not created — "Ports depend on the arguments.".
- `collect` sorts by `(category, name)`; `markdown` — the format: the heading `# Node reference`, the line "N node types in K categories…", a paragraph about hot/cold, the list of categories with counts and anchors, then by category: the list of names, and for every node
  `### \`name\``, the syntax line, `Also:` with the aliases, the description, the tables **Inlets**/**Outlets** (`escape`: `|` → `\|`, a newline → a space) or "No inlets or outlets.". The text and the spaces must not change.
- `help_patch`: the node at `(40, 110)` with sample arguments; a source for the first inlet: `bang` for `Bang`, `float 1` for `Any/Number/Int/Float/Bool`, otherwise no source, at `(40, 40)`; one `print <node>.<outlet name>` per outlet at `(40 + 140·i, 190)`;
  `meta.name = "<name> help"`, `meta.description = the description`. The file name is `file_name(type)` (`node_file_name` of `core`): an allowed one as is; `/` → `__`; otherwise `op_` + the parts (`+` → `plus`, `<=` → `op_lt_eq`).
- The library `./libs` (the Python nodes `lab.*`) takes part in the generation (category `python`), so CI runs `docs` from the repository root with Python enabled.

## 15. The test harness `hy::engine::testing`

Node tests are written on it.

```cpp
class Harness {                                  // virtual clock
 public:
  explicit Harness(Registry);
  Engine engine;
  NodeId add(std::string_view box);              // throws on a parse error; an unknown type → a stub
  void connect(NodeId from, int outlet, NodeId to, int inlet);
  Probe probe(NodeId, int outlet);               // a node of type "__probe", policy Any, inlet Any; its label in the journal is "N:outlet"
  void send(NodeId, int inlet, Value);  void bang(NodeId);
  void advance_ms(std::uint64_t);
  std::vector<std::pair<std::string, Value>> journal();   // everything the probes got, in order; clears it
  std::vector<std::string> logs();  std::vector<EngineEvent> events();
  std::optional<std::string> error(NodeId);
};
Probe probe(Engine&, NodeId, int outlet);        // for real time
std::vector<EngineEvent> run_until(Engine&, std::chrono::milliseconds timeout, std::function<bool()> done);
```

`Probe`: `values()`, `times_ms()`, `take()`, `len()`, `is_empty()`. `__probe` nodes are hidden from clients (names starting with `__` do not get into snapshots).

## 16. Metrics

`Metrics { cascades, deliveries, aborted_cascades, max_stack, lateness: Jitter }`; `Jitter { count, total, max, buckets[7] }` with the limits
`50 µs, 100 µs, 500 µs, 1 ms, 5 ms, 10 ms` and an open last bucket; the bucket is the first one where `late ≤ limit`. The output of `--stats` (stderr) has the lines
(`cascades: N, deliveries: N, aborted: N, max stack: N` / `timed events: N, lateness mean D, max D` / lines of ranges). There is no node profile (`--profile`) yet ([TODO](../TODO.md)).
