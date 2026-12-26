# ADR-0002: The execution model

- Status: accepted
- Date: 2026-11-28
- Related questions: Q2, Q3

## Context

An event dataflow is needed with a precision of about a millisecond, deterministic and
checkable by tests. It has to combine the semantics of Max (hot and cold inlets, an explicit order)
and LabVIEW (a node fires when all inputs are ready). Signal processing at audio rate is not needed.

## Decision

### The scheduler thread
- One scheduler thread owns the graph and all node instances. Nodes share no state
  with other threads, so no locks are needed inside nodes (`Node: Send`, but not `Sync`).
- Everything that comes from outside (IO, Python, OS timers, client commands) gets to the scheduler
  through an inbox (MPSC).

### Time
- `Time` is the logical time, nanoseconds since the engine started (`u64`), monotonic.
- The event queue is a binary heap with the key `(time, seq)`. `seq` is a global counter, so
  events of one time are handled in the order they were put (FIFO).
- The scheduler sleeps until the time of the nearest event; the last ~1 ms is a short wait
  (the strategy is configurable). Then it sets `now = event.time` — the **planned** time, not the actual one.
  So `metro` accumulates no drift even if some events are late.
- Jitter = actual time − logical time; it is measured and available in the diagnostics.
- An external event gets a logical time equal to the real time when it is taken from the inbox,
  but not less than the current `now` (time does not go back).
- All messages of one cascade have the same logical time.

### The cascade and the order of delivery
- A node's handler **does not call its neighbours directly**: it puts outputs into `ctx` (`ctx.emit(outlet, value)`).
- After the handler returns, its outputs are processed depth-first on an explicit stack:
  outputs in the order of the `emit` calls, the connections of each outlet by the field `order`.
  Each delivery is processed with its whole subtree before the next one starts.
- For ordinary graphs this gives the same order as in Max: `trigger b b` first completes
  the right outlet, then the left one (the order is that of `emit` inside `trigger`).
- The difference from Max: a node is not re-entered while its handler is still running.
  Feedback to the same node is delivered after the handler returns.
  The advantages: no stack overflow, no borrowing problems in Rust, code is easier to reason about.
- Protection from endless loops: a limit on the number of deliveries per cascade and a limit on the stack depth
  (configurable). When exceeded, the cascade is aborted and the node where it happened shows an error.

### Inlets and firing policies
- Every inlet has a slot with the last value and a "fresh" flag (it came after the last firing).
- A node gets `on_input(inlet, value, ctx)`. The default implementation puts the value into the slot and
  applies the node's policy:
  - `hot_cold` (the default): every inlet has a hot/cold flag in `NodeSpec` (only inlet 0 is hot by
    default). A hot inlet calls `fire(ctx)`, a cold one only remembers the value;
  - `all_ready`: `fire` is called when fresh data came to all required inlets; after
    firing the "fresh" flags are cleared;
  - `any`: any inlet calls `fire`.
- In `fire` the node reads the slots (`ctx.input(i)`) and knows which inlet caused the firing.
- A node may override `on_input` to handle service messages
  (`reset`, `set …`, `start`/`stop`) or to do something non-standard (`route`, `gate`).
- The policy can be overridden for a node instance by the attribute `@policy`.

### Timers
- `ctx.schedule_at(time, token)` / `ctx.schedule_in(delay, token)` return a cancellation handle.
  The firing comes to `on_timer(token, ctx)` and is the start of a new cascade.

### Asynchronous work and IO
- A node does not block and does no IO in a handler.
- `ctx.spawn(future)` starts a task in the engine's tokio runtime. The result comes to the node as
  the event `on_async(result, ctx)` through the inbox.
- Python nodes and heavy computation (CV) are made the same way, only they run in workers.
- Deleting a node cancels its timers and tasks; late results are dropped by the
  generation of the instance.

### Live editing
- Commands that change the graph run only between cascades, never in the middle of one.
- Node instances not touched by an edit keep their state. Changing a node's arguments
  recreates the instance (attributes change without recreating if the node supports it).

### Determinism and tests
- The clock is a trait: `RealClock` for work, `VirtualClock` for tests (`run_until(t)` without sleeping).
- External events in tests are given with a time. The same input gives the same journal of
  outputs; the tests of nodes and the scheduler are built on this.

## Consequences

- `+` A simple, checkable model without locks on the hot path.
- `+` It combines Max and LabVIEW through a policy, not through two different languages.
- `−` One scheduler thread limits the throughput of the graph to one core.
  Heavy work must go to tasks and workers: this is a rule for authors of nodes.
- `−` The absence of re-entry makes the behaviour differ from Max in rare patches with feedback
  inside one cascade; this behaviour has to be described in the documentation.
- If one core becomes too little, the candidates are isolated subgraphs on different threads
  (as "trailers" of the main graph), but not now.
