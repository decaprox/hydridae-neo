# ADR-0001: The engine is separate from the client, all display goes over the network

- Status: accepted
- Date: 2026-11-28
- Related questions: Q1, Q10, Q12

## Context

The engine has to work next to the instruments (often on a Raspberry Pi without a monitor), while patching and
watching panels are done from another machine. The client is a native application (first egui, then iced, now Qt Widgets — ADR-0012).

## Decision

### Processes
- `hyd` is the engine. The only owner of the graph, the state of nodes and the state of UI widgets.
- `hy-editor` is the client. It does not execute nodes. It shows only what the engine sent.
- The client always connects over the network, to localhost too. There is no separate "local" mode,
  so remote work does not differ from local work and is always tested.
- File paths (patches, libraries, data recordings) always refer to the engine's machine.

### Transport
- One WebSocket connection per client (`tokio-tungstenite`), binary frames only.
- The codec is `postcard` (serde). The message types are in `hy-protocol` and shared by both sides.
- The envelope: `ClientMsg` / `ServerMsg` are enumerations. Requests carry a `req_id`, the reply refers to it.
- Encryption: none by default (LAN). TLS through a reverse proxy, later natively (rustls).
- Discovery: the engine announces `_hydridae._tcp` through mDNS (later).

### Channels and priorities
Within a connection the server keeps send queues with priorities for the client:

| Channel | Contents | Guarantees |
|---|---|---|
| `control` | replies to requests, graph diffs, errors | reliable, in order, the highest priority |
| `values` | values of subscriptions (numbers, widget states) | only the last value is sent for each subscription |
| `data` | arrays, waveform, digital, chart history | lossy: under overload the last one is sent |
| `video` | JPEG frames | lossy, the lowest priority, the rate adapts to the link |

Surplus values of lossy channels are dropped in the engine, not accumulated in a queue.
A slow client does not slow down the scheduler or other clients.

### Connecting
1. `Hello { protocol_version, client_name, token, role: Editor | Viewer }`
2. `Welcome { engine_version, session_id, granted_role, snapshot }` or `Rejected { reason }`.
3. With different major versions of the protocol the connection is refused with a clear error.

### Synchronizing the graph
- The source of truth is the engine. The graph has a revision number.
- The client sends *commands* (create/delete node, connect, move, set attr…). The engine applies them
  between cascades of events and sends a *diff* with the new revision to **all** clients, the author included.
- Dragging nodes and pulling connections are shown locally by the client, which sends one command
  when the mouse is released. There are no other optimistic changes.
- Undo/redo is in the engine (a stack of commands), so it works the same from any client.
- On reconnection: a full snapshot of the graph and the widget states, then diffs again.

### Roles
- There can be only one editor at a time (a lock). The other clients are viewers: they see the patch
  and the panels, and may operate the panel's widgets if an attribute of the panel allows it.
- The lock can be requested; the engine may give it away after an inactivity timeout or on an explicit
  "take over" (with a notice to the current editor).

### Subscriptions
- The client subscribes to `(node, outlet)` or to a widget: `Subscribe { target, max_rate_hz, mode }`.
- `mode`: `latest` (the last value), `decimate` (min/max per bucket, for charts),
  `history` (the initial history from the engine's buffer + increments).
- The client itself subscribes to the widgets on an open panel or in the visible part of the canvas and unsubscribes
  when they go out of view.
- The history of charts (`chart`) is kept in the engine in a ring buffer, so a new client sees the past at once.

### Widgets
- The state of a widget (value, range, units, format) is the attributes and state of a node in the engine.
- An action of the user → `SetWidgetValue`. The engine applies it and sends the new value to all.
  The author's client shows its own value while the slider is dragged, and then takes the engine's value.

### Authorization
- A token in `Hello`. Without a token — read only (if the configuration allows it) or a refusal.

## Consequences

- `+` A headless engine on a Pi and patching from a laptop work out of the box; several viewers come for free.
- `+` A crash of the client does not affect a running patch.
- `−` Everything goes through serialization even locally; the traffic has to be watched (decimation is mandatory).
- `−` The protocol is a public contract between two binaries; versions need discipline.
- There is no separate protocol for "fast" data: if WebSocket runs out of throughput
  (video + DSLogic), a separate UDP/QUIC channel for video is a candidate for a future decision.

## Implementation (phase 2)

- The server: `hy-server`, WebSocket on tokio, `hyd serve`. The client's messages are executed on the engine's
  thread through `EngineHandle::call`; `Hub` (clients, lock, undo, subscriptions) is touched only from there.
- Edits: the server applies a command to a *copy* of the graph and calls `Engine::apply_graph`, a minimal
  reconciliation (delete/add/recreate only the changed nodes, connections, order). Undo/redo is a stack of graph snapshots.
- Synchronization: after every edit `Hub` builds a snapshot and sends a diff (`Snapshot::diff`); on
  open/new — a full snapshot, and subscriptions are dropped (the client subscribes again itself).
- Subscriptions: "taps" (`Engine::tap`) keep the last value of an outlet; every 16 ms the server sends
  the client values no more often than `max_rate_hz` per subscription. Logs are limited to 200 lines per tick.
- For now there is one queue per client; the priority channels `data`/`video` come together with charts and video.
