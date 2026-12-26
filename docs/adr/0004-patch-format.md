# ADR-0004: The patch format and its versions

- Status: accepted
- Date: 2026-11-28
- Related questions: Q4

## Decision

- A patch file is JSON with the extension `.hyp`. An indent of 2 spaces, UTF-8, a newline at the end.
- The order of keys is stable, nodes are sorted by `id`, connections by `(from, order)`.
  Saving without changes gives the same file byte for byte (checked by a round-trip test).

### Structure

```json
{
  "format": "hydridae.patch",
  "version": 1,
  "meta": { "name": "ow18b-logger", "description": "", "saved_with": "0.1.0" },
  "nodes": [
    { "id": 1, "type": "metro", "args": [500], "attrs": { "autostart": true }, "pos": [40, 40] },
    { "id": 2, "type": "ow18b", "args": [], "attrs": { "address": "A4:C1:38:00:00:00" }, "pos": [40, 100] },
    { "id": 3, "type": "gauge", "args": [], "attrs": { "min": 0, "max": 20, "unit": "V" },
      "pos": [40, 180], "panel": { "pos": [10, 10], "size": [160, 160] } },
    { "id": 4, "type": "py", "args": [],
      "attrs": { "inlets": 1, "outlets": 1,
                 "code": ["def fire(x):", "    return x * 2"] },
      "pos": [200, 100] }
  ],
  "connections": [
    { "from": [1, 0], "to": [2, 0], "order": 0 },
    { "from": [2, 0], "to": [3, 0], "order": 0 }
  ],
  "panel": { "size": [800, 480] }
}
```

- `id` is a `u32` integer, unique within the patch (its level of nesting), not reused.
- Ports are addressed by index: `[node_id, port_index]`. Port names are only for display.
- `order` is the fan-out order among the connections of one outlet (ADR-0002); unique within the outlet.
- `args` are creation arguments (they change the instance), `attrs` are named attributes (`@attr` in the node's text).
- `panel` of a node is its place in panel mode; nodes without `panel` are not seen on the panel.
- Multi-line code (Python, `formula`) is stored as an **array of strings**, for readable git diffs.
- The current value of a UI widget is saved in the patch only if the node has `"persist": true` in `attrs`.

### Nesting (version 2, see ADR-0009)
- A subpatch (`p`) keeps its graph right in the node: `"patch": { "nodes": [...], "connections": [...] }`; `id`s inside are a space of their own,
  nesting is arbitrary.
- An abstraction is referred to by name (`"type": "my.lib/averager"`) and looked up on the library search path; its arguments are `#1`, `#2`.
- `meta.args` is the syntax of the arguments of a patch used as an abstraction (an optional field).

### Versions and migrations
- `version` is an integer (now 2: `patch` of a node and `meta.args` were added). For every version `hy-core` has a migration `vN → vN+1` over `serde_json::Value`.
- On loading the migrations are applied in a chain; saving is always in the latest version.
- A patch with a `version` newer than the engine knows is not loaded (a clear error, no attempt to guess).
- An unknown node type does not break loading: the node becomes a "stub" with an error, keeps its
  `args`/`attrs` and is written back unchanged.

## Consequences

- `+` Friendly to git and to editing by hand; the format is the same for files and the clipboard (copy/paste).
- `+` A patch with a missing library opens and loses no data.
- `−` JSON is verbose; acceptable for large patches. A text DSL is a possible second representation later.
