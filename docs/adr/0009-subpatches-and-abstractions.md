# ADR-0009: Subpatches, abstractions, buses, loops, libraries

- Status: accepted
- Date: 2026-11-29
- Related tasks: H-801…H-804, H-806, H-807
- Extends: ADR-0002 (the execution model), ADR-0004 (the patch format)

## Context

The project's goal is a full dataflow language, not only a "processing graph": subpatches with parameters,
loops and branches, variables, multi-instance nodes, libraries in the language itself. Before this a node
was only a leaf of the graph: a piece of a patch could not be reused, and a link between nodes existed
only as a wire.

## Decision

### The execution model: a proxy node and hidden nodes
A node that holds a graph (a subpatch `p`, an instance of an abstraction, `clone`) is a **proxy**. Its slot has
the ports of the nested graph (given by the nodes `inlet` and `outlet` inside, left to right), but it is not
executed itself. The nodes of the nested graph are put into the engine as **hidden nodes** with ids from `0x8000_0000`
(the ids of the document's nodes are always lower), and their connections are added to the routing table:

- a delivery to an inlet of the proxy is redirected to the node `inlet` inside (one more step of the stack);
- connections from an outlet of the proxy start from the node `outlet` inside (when routes are rebuilt).

So a message crosses the boundary without scheduling: this is **one cascade**, depth-first,
with the same determinism (ADR-0002), the fan-out order is kept. Nesting is arbitrary but not
deeper than 16 levels: a recursive abstraction ends with an error, not a hang.

**Reconciling instead of recreating.** Expanding an instance compares every inner node with the running one
(type, arguments, attributes, nested graph): unchanged nodes go on working **with their
state**, changed ones are recreated, new ones start, vanished ones stop. An edit
inside a subpatch (or reloading an abstraction's file) does not reset the counters and metronomes
beside it. Hidden ids are **stable** while the instance is alive: a node inside keeps its id through any edits around it.

**Errors** of a hidden node are raised to the instance (`inside: …`), so a broken node inside
an abstraction is seen on its box.

### Arguments
An instance of an abstraction passes arguments inside: `#1`, `#2`, … in the arguments and attributes of inner
nodes are replaced by the values (a lone `#1` keeps the type: a number stays a number; inside text it is
substituted into the string: `ch#1`). In addition: `#0` is a number unique to the instance (local
names of buses: `send #0-level`), `#i` and `#n` are the number of a copy and the count of copies under `clone`. An argument not given
reads as 0 and is reported as an error on the node. Code (`@code` of Python, `formula`) is not substituted:
`# comment` is not an argument. A plain subpatch `p` has no arguments of its own: it shares the substitution of
the enclosing abstraction (as in Pd).

### Patch format v2
- A node may have `"patch": {"nodes": […], "connections": […]}`, an embedded subpatch (recursively).
  In the code it is `NodeDef::sub`. The `id`s inside a subpatch live in a space of their own.
- `meta.args` is the syntax of the arguments of an abstraction patch (`<gain> <offset>`), for the palette and the reference.
- Version 1 → 2: the migration is the identity (the fields are optional), but a v1 engine must refuse
  a file with `patch`, not fail on an unknown field. v1 files are read and saved as v2.

### Abstractions from files and libraries (H-806)
A `.hyp` file is a node type. The search paths: `hyd --lib DIR` (repeatable), `HYDRIDAE_LIB_PATH`, `./libs` by default.
In a search directory `name.hyp` is the abstraction `name`; a subdirectory is a namespace (`dir/name`);
a subdirectory with **`hylib.toml`** is a library:

```toml
name = "filters"            # the directory's name by default
version = "1.2.0"
description = "Smoothing and thresholds"
requires = ["base >=1.0, <2", "util ^0.3"]
```

The types of a library are named `<library name>/<path>`. Versions are `major.minor.patch`; requirements are
`>= > <= < =`, `^` and `~` as in Cargo, a bare `1.2` means `^1.2`. A library with unmet
requirements (missing, a wrong version, a cycle, a duplicate name) **is not loaded and says why**, the rest
works. A name taken by a built-in node is not overridden (with a warning). An abstraction's factory
is in the registry like any type: the palette, completion and the reference see it without special cases.
Hot reload: polling once a second; changed abstractions are registered again, instances
are reconciled (nested in subpatches and other abstractions too), removed ones become "stubs".
`hyd libs` shows what was found and the reasons of refusals.

### Buses and variables (H-802)
`send name` delivers a value to every `receive name` without a wire; `value name` is a shared
variable (a bang reads, anything else writes). This is a feature of the engine, not a hack on connections: the result
of a node's callback is an ordered list of `Emit::{Out, Bus}`, the delivery stack knows whom an entry is addressed to
(a port or a listener of a bus). The order: that of the calls of `emit`/`send_bus` inside the callback, then listeners
by id. Names are global; `#0` makes them local (see above). Variables and buses are cleared when a patch
is loaded; when a node is recreated its subscriptions are removed.

### Control nodes (H-803)
`iter` (the elements of a list/array), `for` (a range with a step, integers stay integers), `uzi` (N bangs with an index),
`while` (a loop through the patch: the body reports the condition back), `case` (branching by a value, a comparison, a range;
the first match or `@all`), `switch` is an alias of `gate`. All of it runs inside one cascade;
loops are limited (`for`/`uzi` by a million steps, `while` by an argument), the common protection is the limit
of deliveries per cascade (ADR-0002).

### `clone` (H-804)
`clone N name [arguments…]` is N independent copies of an abstraction. The first inlet is `target` (0: all copies,
k: only copy k), the other inlets are the abstraction's inlets; every outlet merges the outlets of all copies.
Inside, `#i` is the number of the copy, `#n` their count. Copies share no state.

### The editor and the server
- **Every client has a scope of its own.** The document is shared, but every client looks at the graph
  it opened: an editor inside a subpatch does not empty the dashboard of a viewer. A client has its own `scope` and its own
  "last snapshot" for diffs (`Client::scope`, `Client::last`), a request has a working copy of the scope.
- The client sees **the engine's ids**: inside a subpatch these are hidden ids. So subscriptions, widgets and statuses work
  without translation; the hub translates ids into local ones only for edits of the graph.
- The requests: `EnterSub`, `ExitSub` (under the editor's lock), `Encapsulate` (the selection → a subpatch, the connections crossing
  the boundary go through new `inlet`/`outlet`, one per inner port, left to right by
  the position of the nodes; the pure function `hy_core::subpatch::encapsulate`). Protocol v5: `Snapshot::scope`.
- Only **embedded `p`** are edited **in place**. An abstraction is a file: it is edited by opening the file; the instances
  are updated by hot reload. Ctrl+Down/Up enter/leave, Ctrl+G encapsulates,
  the line "Up · patch > name" shows the level.
- The panel belongs to the top level of the patch: inside a subpatch "on panel" and the list of widgets are not available.
- Undo works on the document as a whole; if undo removes an open subpatch, it is closed for everyone who opened it.

### The reference (H-807)
`hyd docs --out docs/nodes.md --patches examples/help` (`make docs`): a Markdown reference from the registry (the ports are taken from
a real instance, nodes with required arguments get sample ones) and a help patch for every
node: a source at the first inlet and a `print` at every outlet. The exceptions (`clone`, `pack.bin`, `unpack.bin`)
are fixed by a test: a new node without help fails the test.

## Consequences
- `+` Reuse and libraries in the language itself without a new execution model and without losing determinism.
- `+` An edit inside a subpatch is live: the state of the other nodes is kept.
- `+` One mechanism for `p`, abstractions and `clone`; the palette, the reference and hot reload work without special cases.
- `−` Hidden nodes live in the engine but not in `patch.graph`: everything that walks the document's graph
  (copying, saving) sees only the hierarchical form. That is what is needed, but an inner node cannot be found by a
  document id (`Engine::local_path` / `visible_id` are for that).
- `−` Widgets inside subpatches and abstractions work (their state goes to clients) but cannot be put on the panel
  (there is no "graph on parent").
- `−` An abstraction cannot be edited in an instance's window, only by opening the file.
- `−` The states of hidden nodes' widgets are sent to all clients although only those looking inside need them (clients
  ignore them); to be optimized when needed.
