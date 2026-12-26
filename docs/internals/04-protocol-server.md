# 04. Protocol, hub, server, client session

The decision is ADR-0001.
Modules: `hy::protocol` (types + codec), `hy::hub` (session logic, no sockets), `hy::server` (the Qt transport), `hy::client` (the client session, no sockets),
`hy::client_qt` (the client's Qt transport).

Sections: 1 transport · 2 postcard encoding · 3 message catalogue · 4 handshake and roles · 5 requests · 6 snapshots and diffs ·
7 subscriptions and value streams · 8 send queue · 9 client session · 10 security · 11 tests.

## 1. Transport

- WebSocket (RFC 6455), **binary frames only**; one `ClientMsg`/`ServerMsg` per frame; text frames are ignored. TCP_NODELAY.
- The default port is `7477`; the client's address is `host:port` (the scheme `ws://` is added).
- The client's first message is `Hello`, waited for no longer than **5 s**; otherwise close. If the first message is not `Hello` — close.
- The message size limit is at least 64 MiB (a snapshot of a big patch, video frames, arrays).
- Encryption: none by default (LAN). **MAY**: `--tls-cert/--tls-key` → `wss://` (`QSslConfiguration`); the client accepts `wss://`.

## 2. Encoding: postcard (normative)

The wire format is [postcard](https://postcard.jamesmunns.com/wire-format) without additions. It is written and read by hand (≈300 lines of C++), without code generation,
by the functions `put(Writer&, const T&)` / `get(Reader&, T&)` for every type. The rules:

| Type | Encoding |
|---|---|
| `bool` | 1 byte `00`/`01` |
| `u8` | 1 byte |
| `u16`, `u32`, `u64` | varint LEB128 (the low 7 bits first, the top bit of a byte means "more follows") |
| `i16`, `i32`, `i64` | zigzag (`(n << 1) ^ (n >> 63)`), then varint |
| `f32`, `f64` | IEEE-754 little-endian, 4/8 bytes |
| `String`, `Symbol` | varint length in bytes + UTF-8 |
| `Vec<T>`, `Arc<[T]>` | varint number of elements + the elements; for `u8` that is just the bytes |
| `Option<T>` | `00` — none; `01` + the value |
| `[T; N]`, a tuple | the elements in a row, **without** a length |
| `struct` | the fields in a row in declaration order, without names or a length |
| newtype (`NodeId`, `Timestamp`, `Symbol`…) | as the inner type |
| `enum` | varint variant number (from 0, in declaration order) + the variant's fields in a row |
| `BTreeMap<K,V>` | varint number of pairs + the pairs `(K, V)` in a row in key order |
| `Box<T>` | as `T` |

The decoder **MUST** reject (not crash on): reading past the end of the buffer, a variant number out of range, invalid UTF-8, varint overflow,
a length greater than the remaining bytes, and trailing bytes after the message. Any decoding error means that the client/server breaks the connection with a log line
(the server prints the error and skips the frame).

**Reference vectors:** [tests/vectors/protocol-v5.txt](../../tests/vectors/protocol-v5.txt) — the hex encoding of representative messages (every branch of `Value`, `Hello`, `Request`,
`Response`, `Snapshot`, `Diff`, `Welcome`…). The codec test: build a value, encode it, compare with the hex,
decode it back and get an equal value. Examples to read by hand:

```
Hello{protocol:5, client:"ed", token:Some("t"), role:Editor}      00 05 02 6564 01 01 74 00
Request{id:300, Undo}                                              01 ac02 0b
Value::Int(300)                                                    02 d804           (zigzag 600 → varint)
Value::Quantity{2.0, "V"}                                          04 0000000000000040 01 56
Subscribe{sub:1, outlet:(2,1), max_rate_hz:15.0}                   02 01 02 01 0000 7041
```

## 3. Message catalogue

The variant number is in parentheses; **the order must not change**. `NodeId = u32`, `PortRef = {node: NodeId, port: u16}`, `ReqId = u64`, `SubId = u32`.
The types `Value`, `Array`, `PortType`, `Ports`, `PortSpec`, `NodeDoc`, `PanelPlacement`, `Connection` are as in [02-core](02-core.md).

```
Role: Editor(0) | Viewer(1)

Hello { protocol: u32, client: String, token: Option<String>, role: Role }

ClientMsg:
  Hello(Hello)(0)
  Request { id: ReqId, req: Request }(1)
  Subscribe { sub: SubId, outlet: PortRef, max_rate_hz: f32 }(2)
  Unsubscribe { sub: SubId }(3)

Request:                                    # "E" — needs the editor lock
  CreateNode { text: String, pos: [f32;2] }(0)            E
  SetText { node: NodeId, text: String }(1)               E
  DeleteNodes { nodes: Vec<NodeId> }(2)                   E
  MoveNodes { moves: Vec<(NodeId,[f32;2])> }(3)           E
  Connect { from: PortRef, to: PortRef }(4)               E
  Disconnect { from: PortRef, to: PortRef }(5)            E
  Reorder { from: PortRef, to: PortRef, index: u32 }(6)   E
  SetAttr { node: NodeId, name: String, value: Option<Value> }(7)   E    # None — remove
  SetPanel { node: NodeId, panel: Option<PanelPlacement> }(8)       E
  Paste { fragment: String, offset: [f32;2] }(9)          E
  Encapsulate { nodes: Vec<NodeId> }(10)                  E
  Undo(11)  Redo(12)  New(13)                             E
  Open { path: String }(14)                               E
  EnterSub { node: NodeId }(15)  ExitSub(16)              E
  Save { path: Option<String> }(17)                       E
  SendValue { to: PortRef, value: Value }(18)             E
  WidgetInput { node: NodeId, value: Value }(19)          the editor; a viewer — only with --viewers-control
  Copy { nodes: Vec<NodeId> }(20)                         anyone
  ListFiles { dir: String }(21)                           anyone
  TakeLock(22)                                            anyone
  SetPanels { items: Vec<(NodeId, Option<PanelPlacement>)> }(23)   E    # C++ extension (X-27)
  ListChoices { type: String }(24)                            -    # C++ extension (X-30) → Choices
  ReadPatch { path: String }(25)                              -    # C++ extension (X-31) → PatchText
  ListDir { dir: String }(26)                                 -    # C++ extension (X-32) → Dir
  ListPlaces(27)                                              -    # C++ extension (X-33) → Places
  LspSend { body: String }(28)                                E    # C++ extension (X-34)
  GetEngineSettings(29)                                       -    # C++ extension (X-35) → EngineSettings
  SetEngineSettings { settings: EngineSettings }(30)          E    # C++ extension (X-35) → EngineSettings
  SendAndSet { to: PortRef, value: Value, text: String }(31)  E    # C++ extension (X-36)
  ExportData { node: NodeId }(32)                             -    # C++ extension (X-37) → NodeData

Response:
  Ok(0) | Error(String)(1) | Created(NodeId)(2) | Pasted(Vec<NodeId>)(3) | Fragment(String)(4)
  Files { dir: String, entries: Vec<FileEntry{ name: String, is_dir: bool }> }(5)

ServerMsg:
  Welcome(Welcome)(0)                       # Box<Welcome> — encoded as Welcome
  Rejected { reason: String }(1)
  Reply { id: ReqId, result: Response }(2)
  Snapshot(Snapshot)(3)
  Diff(Diff)(4)
  Values(Vec<(SubId, Value)>)(5)
  Log { node: Option<NodeId>, text: String }(6)
  NodeStatus { node: NodeId, error: Option<String> }(7)       # a node's error (None — cleared)
  NodeInfo { node: NodeId, status: Option<String> }(8)        # a node's short status
  UiStates(Vec<(NodeId, Value)>)(9)
  NodeTypes(Vec<NodeDoc>)(10)
  Lock { editor: Option<String>, you: Role }(11)

Welcome { engine_version: String, session: u64, role: Role, editor: Option<String>,
          node_types: Vec<NodeDoc>, snapshot: Snapshot, ui_states: Vec<(NodeId, Value)>, viewers_control: bool }
DocInfo { path: Option<String>, name: String, dirty: bool, can_undo: bool, can_redo: bool }
NodeView { id: NodeId, ty: String, text: String, pos: [f32;2], ports: Ports, error: Option<String>, status: Option<String>,
           args: Vec<Value>, attrs: BTreeMap<String,Value>, widget: Option<String>, panel: Option<PanelPlacement> }
ScopeStep { node: NodeId, name: String }
Snapshot { revision: u64, doc: DocInfo, scope: Vec<ScopeStep>, nodes: Vec<NodeView>, connections: Vec<Connection> }
Diff { revision: u64, doc: Option<DocInfo>, upserted: Vec<NodeView>, removed: Vec<NodeId>, connections: Option<Vec<Connection>> }
```

`PROTOCOL_VERSION = 5`, `DEFAULT_PORT = 7477`. A change of any type or of the variant order means a new version and an ADR entry.

**Extensions of v5** (X-27): new variants are **added at the end** of the enumeration without changing the version: the numbers and fields of the earlier ones do not change, and the 41 vectors of `protocol-v5.txt` stay as they are. An old engine without the extensions breaks the connection on an unknown variant number, so the client sends an extension only when the engine knows it: `SetPanels` — if `note` (X-18) is among the node types in `Welcome`; otherwise the earlier requests one by one. The extensions:

- **X-30**: `ListChoices { type }` — what the parameters of a node type can take now; the reply is `Response::Choices { type: String, params: Vec<ParamChoices> }` (variant 6), `ParamChoices { param: String, items: Vec<Choice> }`, `Choice { value: String, label: String }`; `param` is an argument number (`"0"`) or `@` and an attribute name (`"@source"`). The engine takes the lists from providers that modules register in the registry (`Registry::add_choices`; called on the scheduler thread, an exception means an empty list). The request needs no lock (like `ListFiles`); the client sends it by the same sign as `SetPanels`.
- **X-31**: `ReadPatch { path }` — the text of a patch file (the path as for `Open`; only `.hyp`, at most 2 MB, otherwise `Error`); the reply is `Response::PatchText { path: String, json: String }` (variant 7). It serves the preview of the file dialog; no lock.
- **X-32**: `ListDir { dir }` — every entry of a directory except hidden ones (not only patches, unlike `ListFiles`), with size and modification time; the reply is `Response::Dir { dir: String, entries: Vec<DirEntry> }` (variant 8), `DirEntry { name: String, is_dir: bool, size: u64, modified: i64 }` (seconds since 1970), directories first, then by name; no lock.
- **X-33**: `ListPlaces` — the reply is `Response::Places { root: String, places: Vec<Place> }` (variant 9), `Place { section: String, name: String, path: String }`: `root` is the absolute path of the engine's working folder (`--root`), the places are `system` (Home, `/`) and `volume` (mounted in `/media`, `/run/media`, `/mnt`), the paths are absolute.
- **X-34**: **LSP forwarded from the engine's machine.** `LspSend { body }` (the editor only: it starts a process) is the JSON body of a Language Server Protocol message; the engine keeps **one language server per client** (started by the first message, `SIGKILL` when the client leaves) and forwards its messages to that client as the server message `ServerMsg::LspMessage { body }` (variant 12, after `Lock`; sent only to a client that began itself). The candidates: `$HY_PYTHON_LSP`; with a venv — its `bin/pylsp`, its `bin/python -c <the built-in jedi server>`; `pylsp`, `jedi-language-server`, `python3 -c <the same server>`; the first one that answers is taken: a candidate that ends silently is replaced by the next one, which is sent the messages that have already come. The servers' `PYTHONPATH` is the `site-packages` of the engine's venv and the directory of the engine's SDK. If no program exists — `Error("no language server on the engine")` and the client starts its own server.
- **X-35**: **engine settings from the editor.** `EngineSettings { python_venv: String, python_timeout_ms: u32, lsp_command: String, lib_dirs: Vec<String> }` (`lib_dirs` was added on 2026-12-06: an editor and a `hyd` with and without this field do not understand each other in these two messages) is what `hyd` keeps in `$XDG_CONFIG_HOME/hydridae/hyd.json` (`$HYD_SETTINGS` — another file; see 07 §1.1). `GetEngineSettings` (anyone) and `SetEngineSettings { settings }` (the editor only) are answered with `Response::EngineSettings { settings, file, python, venv, venv_from, lsp, restart: bool, notes: Vec<String> }` (variant 10): the saved settings, the file's path, the version of the embedded Python (`""` — no Python), the venv in use and where it came from (`--python-venv`, `HYDRIDAE_VENV`, `VIRTUAL_ENV`, `settings`), the language server that would start now, `restart` — the saved venv or library folders take effect after `hyd` restarts, and notes (a flag or a variable overrides a setting). `SetEngineSettings` checks the venv (like `--python-venv`), otherwise `Error` with the reason; the timeout applies at once, the language server command — to servers started afterwards. An engine without settings answers `Error("this engine has no settings")`.
- **X-36**: `SendAndSet { to, value, text }` — a value for an inlet that corresponds to an argument (`interval` of `metro`) and the new box text with that argument: the engine first sends the value to the running node, then changes the definition (the type must match, otherwise `Error`; hidden attributes are kept) and, if only the arguments changed, **does not recreate the node** (`Engine::apply_graph(target, keep)`): the metro goes on ticking with the new interval. It is one undo step; inside an open subpatch the node is recreated, as with `SetText`. To an engine without the extensions the client sends only `SendValue`.
- **X-37**: `ExportData { node }` (anyone) — all the data a widget holds (`Node::export_data`; for now `chart`: a list of series `[[t…],[v…]]`, every point, without the thinning of `ui_state`), the reply is `Response::NodeData { node, wall_base_ns: i64, data: Value }` (variant 11): `wall_base_ns` is the wall time of the engine's logical 0 (ns since the Unix epoch), the times of `chart` are logical seconds. A node without data — `Error`.
- **X-43**: **presets** — snapshots of the values of the document's input widgets, kept in the patch (02 §7.1). `ListPresets` (anyone), `StorePreset { name }` (the editor: the values of now under a name; the same name is replaced, spaces at the ends are dropped, an empty one is `Error`), `DeletePreset { name }` (the editor); all three are answered with `Response::Presets { names: Vec<String> }` (variant 12); `RecallPreset { name }` is like `WidgetInput` (the editor, viewers with `--viewers-control`): every widget of the preset that still exists and is of the same kind gets `on_ui(value)` in a cascade of its own, as if the user had moved it (the outlets fire); no such preset — `Error("no preset `…`")`. The numbers: `ListPresets` 33, `StorePreset` 34, `RecallPreset` 35, `DeletePreset` 36. Storing and deleting make the document changed (`dirty`); there is no undo step.
- **X-48**: **files of the engine's machine.** `ReadFile { path }` (37) — a file's bytes, the reply is `Response::FileData { path: String, data: Vec<u8> }` (variant 13); `WriteFile { path, data: Vec<u8>, overwrite: bool }` (38) — an atomic write (a temporary file and a rename), the reply is `Ok`. The path is as for `Open`: an absolute one as is, a relative one from `--root`. At most 32 MB; a folder, no such file, no destination folder — `Error`; the file exists and `overwrite` is false — `Error("exists: <path>")` (the editor asks whether to replace it). Both are for the editor only. The file dialog with the tabs Engine / This computer, the file of the `csv` node (the "…" button of the path field in the inspector: a file of this machine is first copied to the engine, into the folder of the open patch), saving a chart's CSV on either machine and the window File → Copy files… (copying both ways) stand on them. **MakeDir**: `MakeDir { path }` (39, the editor only) — a new folder (the path as for `WriteFile`), the reply is `Ok`; the parent folder must exist; if it is already there — `Error("exists: <path>")`. The new-folder button of the save dialog (and of choosing a folder) on the engine's machine stands on it.

## 4. Handshake, roles, the lock

1. Client → `Hello{protocol, client, token, role}`.
2. The server checks: `protocol == 5`, otherwise `Rejected("protocol version mismatch: engine 5, client N")` and close; if the server has a token and `hello.token != token` — `Rejected("invalid token")`. **X-44**: clients from trusted networks (`--trust`, `HYD_TRUST`; `ServerConfig::trusted`) enter **without a token** (and with a wrong one too); an IPv4 address written as IPv6 (`::ffff:a.b.c.d`) is compared as IPv4.
   The token is compared in constant time.
3. The client's name for the lock and the logs is `"{client} ({peer})"`.
4. Role: `Editor` is given only if it was asked for and the lock is free, otherwise `Viewer`.
5. Server → `Welcome` (holds `node_types` — the type registry, a full snapshot of the top level and the states of all widgets), then `Lock{editor, you}` is sent to every client.
6. One editor at a time. `TakeLock` takes the lock from its holder (whose role → `Viewer`), everyone gets `Lock`. The editor left — the lock is free, everyone gets `Lock`.
7. A request that needs the lock, from a viewer → `Reply{Error("read-only: you do not hold the edit lock")}`. The same for `WidgetInput` from a viewer without `--viewers-control`.
   There may be any number of viewers; a viewer has `Copy`, `ListFiles`, `TakeLock` and subscriptions.

## 5. Requests (the behaviour of `Hub`)

Every request runs on the scheduler thread between cascades (`EngineHandle::call`). The answer is `Reply{id, result}`; an error is `Response::Error(text)`.
The ids in a request and in a reply are **the ones the client sees in its scope** (see 6.3).

A graph edit (`CreateNode, SetText, DeleteNodes, MoveNodes, Connect, Disconnect, Reorder, SetAttr, SetPanel, SetPanels, Paste, Encapsulate`) goes through the single function `edit`:

1. `before` = a copy of the whole document graph (with nested subpatches); `root` = a copy of `before`; choose in `root` the graph of the client's open scope (the root or a subpatch);
2. apply the edit to this copy; an error → the reply `Error`, nothing changes (nothing goes into undo);
3. `engine.apply_graph(root)`; problems go to the log as lines `Log{node: None}`;
4. `undo.push(before)` (depth 200, the oldest is pushed out), `redo.clear()`, `dirty = true`;
5. `publish` — send the diffs.

| Request | Effect and reply |
|---|---|
| `CreateNode{text,pos}` | `parse_box`; the type `p` gets an empty subpatch; → `Created(id)` (the visible id). A text error → `Error` |
| `SetText{node,text}` | type/arguments/attributes from the text; hidden attributes (`code`, `size`) that are not in the text are **kept**; changing the type from/to `p` creates/removes `sub`; → `Ok` |
| `DeleteNodes` | remove the nodes and their connections |
| `MoveNodes` | `pos` of the listed ones |
| `Connect{from,to}` | the engine's `check_ports` (`no node #N`, `node #N has no outlet P`, `node #N has no inlet P`), then `Graph::connect`; a duplicate — `connection already exists` |
| `Disconnect`, `Reorder` | `Graph::disconnect` / `Graph::reorder(index)` |
| `SetAttr{node,name,value}` | `Some` — write, `None` — remove the attribute |
| `SetPanel{node,panel}` | the place on the panel or `None` |
| `SetPanels{items}` | the same for several nodes **in one edit, that is one undo step** (X-27); an unknown node → `Error("no node #N")` and **nothing** changes; an empty list — `Ok` without an edit (no undo step) |
| `Paste{fragment,offset}` | `fragment` is **a complete patch JSON** (as `Copy` returns); the nodes get new ids (`add_node`), positions are shifted by `offset`; connections — only between the pasted ones, by `sorted_connections` (new `order`s); → `Pasted(ids ascending)` |
| `Copy{nodes}` | a patch JSON (`Patch::to_json_string`) of the chosen nodes and the connections **between them** in the open scope; → `Fragment(text)`; usable as clipboard text |
| `Encapsulate{nodes}` | `encapsulate` (02 §9); → `Created(id of the new p)` |
| `EnterSub{node}` | the node must be an embedded subpatch (`p` with `sub`), otherwise ``Error("`{text}` is not a subpatch (abstractions are files: open the file to edit it)")``; the client's scope `scope.push(node)`; the client gets a new `Snapshot` |
| `ExitSub` | `scope.pop()` or `Error("already at the top level")`; a new `Snapshot` to the client |
| `Undo` / `Redo` | move the graph between the stacks (`redo.push(current)`, `apply_graph(target)`); an empty stack — `Error("nothing to undo")`/`("nothing to redo")`; then for every client whose open subpatch disappeared the scope is cut to the depth that exists and a `Snapshot` is sent; `publish` |
| `New` | `engine.load(Patch::new())`, reset the document (path `None`, undo/redo empty, scopes reset), `Snapshot` to everyone |
| `Open{path}` | the path is relative to `root`; read, `Patch::from_json_str`, `engine.load`, reset the document; an error — `Error("{path}: {reason}")` |
| `Save{path}` | the path = the argument or the current one; no path — ``Error("the document has no path yet: use Save As")``; without an extension `.hyp` is added; `meta.saved_with = engine_version`; an empty `meta.name` ← the file name without the extension; create the directories; write `to_json_string`; `path = …`, `dirty = false`, `publish` |
| `SendValue{to,value}` | `engine.send(to, value)` (a new cascade) |
| `WidgetInput{node,value}` | the node must be a widget, otherwise `Error("#N is not a widget")`; `engine.ui_input` |
| `ListFiles{dir}` | the entries of a directory: directories and `*.hyp` files, without names starting with `.`; directories first, then by name (by bytes); → `Files{dir, entries}` |
| `TakeLock` | see section 4 |

**Paths (`resolve`)** are not limited (2026-12-03): an absolute path is taken as is, a relative one from `--root` (by default the working folder of `hyd`); `..` and links leading outside are allowed. So a client with access to the engine can read and write patches wherever the engine's user can; keep this in mind when working over a network (`--token`, `--listen` on 127.0.0.1).

## 6. Snapshots and diffs

### 6.1. Snapshot and diff (pure functions of `hy::protocol`)

- `Snapshot::diff(old, new) -> optional<Diff>`: `upserted` — the nodes of `new` that are not in `old` or are not equal (deep equality of `NodeView`); `removed` — the ids of `old` that are not in `new`;
  `connections` — the full list of `new` if the connection lists differ; `doc` — if it differs. Nothing changed → `nullopt`. `Diff.revision = new.revision`.
- `Snapshot::apply(Diff)`: `revision = d.revision`; `doc` if present; remove `removed`; replace/add for `upserted`; **sort the nodes by id**; replace `connections` if present.
- The connections in a snapshot are in the canonical order `(from, order, to)`.
- Nodes whose type starts with `__` do not get into snapshots.

### 6.2. Sending

For every client the hub keeps `last` — the last thing it was told — and its scope `scope`. `publish(e)`: for every client build a snapshot of its scope (cached per scope), compute the diff against `last`,
send the `Diff` and replace `last`. If anything was sent to anyone — `revision += 1`.
A full `Snapshot` is sent: on `New`/`Open` to everyone, on entering/leaving a subpatch and when a scope is cut — to that client; the client's (or everyone's) subscriptions are then reset, and the client subscribes again itself.
Errors and statuses of nodes go as separate messages `NodeStatus`/`NodeInfo` **and** are applied to `last` (so that the next diff does not repeat them). A message is sent to a client only if the node is visible in its `last`.

### 6.3. Scopes

The document is shared, but every client looks at its own graph: `scope = [subpatch id, …]` (engine ids, as the client sees them). A request runs in its author's scope: `local(id)` translates a visible id into the local id of the open graph
(`engine.local_path`; it must belong to the open graph, otherwise the error `#N is not in the open graph`), `visible(local)` goes back (`engine.visible_id`).
`ScopeStep.name` is the subpatch's first argument (`p` by default). The panel belongs to the top level; inside a subpatch "on the panel" is not available (decided by the client).

## 7. Subscriptions and value streams

- `Subscribe{sub, outlet, max_rate_hz}`: if there is no such outlet — `Log{node, "cannot subscribe: no outlet N:P"}` **to this client only**; otherwise (an old subscription with the same `sub` is replaced) a tap `engine.tap(outlet)` is created;
  the rate is clamped to `[0.5, 120]` Hz, a non-number → 30. `Unsubscribe{sub}` removes the tap.
- Every 16 ms (`FLUSH_PERIOD`) there is a tick on the scheduler thread: the tap values go into the subscription's `pending` (the last one wins); a subscription is due if `≥ 1/rate` has passed since the previous sending (the first — at once);
  all due values of a client go in one `Values(vec<(sub, value)>)`.
- Widget states: at most once in 33 ms (`UI_PERIOD`), `take_ui_updates()` → `UiStates` to **all** clients. (The states of hidden nodes go only to clients
  that have the corresponding scope open: X-02.)
- The log: at most 200 lines per tick; beyond that — one line `... N log lines dropped (too many)`.
- The error event `NodeError` → `NodeStatus{node, Some(msg)}` to the clients that see the node and whose error differs; `NodeOk` — `None`. The engine's `NodeStatus` → `NodeInfo`.
- On `Open`/`New` all taps and subscriptions are reset (the node ids of the new document have nothing to do with the old ones); after libraries are reloaded — `NodeTypes(the full list)` and a fresh `publish`.

## 8. Send queue

Every client has its own queue with priorities (X-01), **on the server's side, without a change of the format**:

| Class | What | Policy |
|---|---|---|
| `control` | `Welcome, Rejected, Reply, Snapshot, Diff, Log, NodeStatus, NodeInfo, NodeTypes, Lock` | reliable, in order, the highest priority, never pushed out |
| `values` | `Values`, `UiStates` with scalars and small values | merging: only the last value is kept for every key (`SubId` / `NodeId`) |
| `data` | `UiStates`/`Values` with `Array`, `Waveform`, `Digital`, lists of arrays (`chart`, `plot`, `xy`, `histogram`, `logic`) | merging by key; sent only if the socket is "empty" (nothing accumulated in `bufferedAmount`) |
| `video` | `UiStates` of nodes of the kind `video` (JPEG frames) | merging by key; the lowest priority; sent last and only with an empty socket buffer |

The send scheduler: on every "socket ready" (`bytesWritten` / an empty `bufferedAmount`) — first all of `control`, then `values`, `data`, `video`. One logical `UiStates` may be
split into several messages by class. A slow client does not hold back the engine or other clients: accumulation is limited by merging, and `control` over the limit (256 MiB per client by default) means the client is disconnected with a log line.

### 8.1. Slow links (X-41)

An extension of protocol v5 for the clients of this repository. Old engines do not know it: they skip an unknown frame, and the client gets ordinary v5.

- **`Options`** (`ClientMsg`, variant 4) — the client sends it right after `Hello`: `series: bool`, `f32: bool`, `compress: bool`, `max_rate_hz: f32`. Before it the engine sends ordinary v5 (`Welcome` is always full).
- **`UiSeries`** (`ServerMsg`, variant 13) — `chart` for a client with `series`: instead of the chart's whole window (up to 1000 points per series, 30 times a second) only the new points. `{f32: bool, items: vec<{node, reset: bool, keep_from: f64, series: vec<points>}>}`; the points of a series on the wire are `n`, `x[0]` as `f64`, then `n` offsets `x[i] − x[0]` and `n` values `y[i]` (`f32` or `f64`, as `f32` says; offsets keep milliseconds even after the engine has run for days). `reset` — the series replace what the client has (thinned, like `ui_state`); otherwise they are appended, and points older than the last one present are dropped (a frame may repeat points of a state already received). Then the client removes the points with `x < keep_from`. The session keeps the state in the earlier form (a list of `[x, y]`), so drawing does not change. The node decides itself (`Node::ui_series`): a reset comes after `clear`, a change of `@span`/`@keep`, when there are more than 1000 new points per frame and when the client would accumulate more than 3000 appended points.
- **`f32`** — `f64` arrays in `UiStates` go to such a client as `f32` (the `Values` of subscriptions are unchanged: those are numbers people read).
- **`Packed`** (`ServerMsg`, variant 14) — `{zlib: vec<u8>}`: another message, encoded and compressed (the `qCompress` format: the size as a big-endian `u32`, then a zlib stream). The server compresses frames from 512 bytes for a client with `compress` if the result is smaller; the client's transport unpacks them, the session never sees `Packed`.
- **`max_rate_hz`** — values, widget states, `UiSeries` and video go in "rounds" at most at this rate (a round carries everything accumulated; between rounds the queue merges by key and appends chart points). Control messages are not delayed.
- **The kernel's buffer.** The server accepts TCP connections itself and knows the descriptor of each: the classes `data`, `UiSeries` and `video` go only when the kernel holds less than 32 KB unsent (`SIOCOUTQNSD`); otherwise on a slow link the frames would pile up in the kernel's buffer (up to megabytes, seconds of delay) instead of the queue, where new ones replace old ones. The server's timer (16 ms) checks such queues.
- The editor: the connection window has "compress (slow link)" and "Updates" (as the engine sends / 20 / 10 / 5 / 2 / 1 per second), the settings are `compress` and `max_rate_hz`; `series` and `f32` are always on.

## 9. Client session (`hy::client::Session`)

A session is a mirror of the engine's state plus a journal of requests, **without a GUI or sockets**: the transport is supplied (`Transport`: `send(ClientMsg)`, `poll() -> optional<NetEvent{Msg|Closed}>`).
For tests there is `LoopbackTransport`, which connects a session to a `Hub` directly (without WebSocket).

State: `snapshot`, `node_types`, `role`, `editor`, `logs` (≤ 1000 lines: `{node?, text, error}`), `values: map<PortRef, Value>`, subscriptions (`subs`, `sub_ports`, `next_sub`),
`next_req`, `pending: map<ReqId, Pending>`, `status` (the last request error with its time), `files`, `select` (what to select after a reply), `clipboard`, `ui_states: map<NodeId, Value>`,
`ui_local` (values the user entered, until the engine's echo), `ui_changed_at`, `viewers_control`, `reserved_panel`.

Handling messages:

| Message | Action |
|---|---|
| `Welcome` | `welcomed = true`; take the version, role, editor, node types, snapshot, `ui_states`, `viewers_control` |
| `Rejected{reason}` | return the reason (the connection is closed) |
| `Reply` | by `Pending`: `Error(e)` → to the log as an error and to `status`; `Created(n)` with `Select` → select it; with `OnPanel(size)` → select it and put it on the panel (`SetPanel` at the first free place, `reserved_panel`); `Pasted(ids)` → select them; `Fragment(f)` with `Duplicate` → `Paste{f, offset [20,20]}` at once, otherwise to the clipboard; `Files{..}` → `files` |
| `Snapshot` | reset subscriptions, values, `ui_states`, `ui_local`, `reserved_panel`; take the snapshot |
| `Diff` | drop the subscription values of removed nodes; `snapshot.apply(d)`; clear `reserved_panel` for the nodes whose placement is confirmed |
| `Values` | `values[sub_ports[sub]] = v` |
| `Log` | to the log |
| `NodeStatus` | update the node's `error`; a non-empty error goes to the log as an error |
| `NodeInfo` | update the node's `status` |
| `NodeTypes` | replace `node_types` |
| `UiStates` | for every value that changed record the time; replace |
| `Lock` | `editor`, `role` |

Declarative subscriptions: `want_values(list<PortRef>)` brings the set of subscriptions to the list: extra ones — `Unsubscribe`, missing ones — `Subscribe{sub = ++next_sub, max_rate_hz = 15}`.
`widget_input(node, value)`: if `value != Bang` — remember it in `ui_local` with the time; send `WidgetInput`. `widget_state(id)` returns `ui_local` while it is younger than **400 ms**, otherwise the engine's state.
`can_edit() = role == Editor`; `can_operate() = can_edit() || viewers_control`.

## 10. Security

- The token: `--token`/`HYD_TOKEN`; without a token on a non-loopback address there is a warning at start (see 03 §13). `--trust "loopback 192.168.1.0/24 10.0.0.5"` (repeatable, the lists add up; otherwise `HYD_TRUST`): the addresses and subnets that need no token; `loopback` is 127.0.0.0/8 and ::1; a parse error refuses to start with `--trust: not an address or a subnet: '…'`. With a token and a non-empty list there is a line `no token needed from: …` on stderr.
- **Connection liveness** (X-46): every `ping_period` (5 s) the server sends each client a WebSocket ping; a client that has sent neither a message nor a pong for `silence` (15 s) is disconnected (`dropped <peer>: no answer for 15 s` in the log), so an editor cut off without a goodbye does not hold the lock. The client (`WebSocketTransport::Timing`): no connection within 5 s — `NetClosed("no answer from the engine")`; a ping every 2 s, 6 s of silence — `NetClosed("the engine stopped answering")`.
- Device passwords (`mqtt`) come only from the environment, not from the patch and not over the protocol.
- File paths are not limited by `--root` (section 5).
- The size of an incoming frame is limited; the number of simultaneous clients is 32 by default (configurable).
- Plugins are native code without a sandbox (ADR-0010); they are loaded only by the flag `--plugin`.

## 11. Tests

- The codec: every vector of `protocol-v5.txt` both ways; random (property) tests "encode → decode"; a fuzzer on the decoder (libFuzzer) — refusal without a crash.
- `diff`/`apply` (`diff_and_apply`, `garbage_is_an_error`, `messages_round_trip`).
- The hub on `LoopbackTransport` — the scenarios of `src/hub/tests`: `edit_sync_subscribe_undo`, `logs_and_node_errors_reach_clients`, `token_and_version_are_checked`,
  `widgets_state_input_attrs_panel`, `a_subpatch_is_opened_edited_and_closed`, `only_embedded_subpatches_can_be_opened`, `encapsulating_a_selection_makes_a_working_subpatch`,
  `undoing_the_creation_of_the_open_subpatch_leaves_it`, `copy_and_paste_work_inside_a_subpatch_and_the_file_keeps_it`, `clients_look_at_different_graphs_of_the_same_document`.
- The server on a real `QWebSocket`: the same scenarios over the network; the handshake (timeout, wrong version, token); a slow client does not hold back the scheduler (jitter measured with a reader that hangs).
