# Documentation index

What is where, with line ranges. **Do not read whole files**: find the section and read its range: `sed -n 'A,Bp' file`.

This file is generated: `make docs-index` (file descriptions are in `docs/tools/index_summaries.tsv`).

- A node is in the `nodes.md` block below: `name@line`; the entry ends one line before the next one. `make docs` generates `nodes.md`.
- "Why so" is in `adr/`; where `internals/` says otherwise, `internals/` is right.
- What is not done is in `TODO.md`. Golden traces and vectors are in `tests/golden/`, `tests/vectors/`: hundreds of files, open only the one you need.

Notation: `lines · size in thousands of characters · section`; `≈ tok` is a rough estimate of tokens.

### internals/README.md · 47 lines · 3.1k chars · ≈0.9k tok
Map of chapters, public contracts, glossary, X/D/M tags in the code

### internals/01-architecture.md · 305 lines · 21.3k chars · ≈6.1k tok
Modules, threads, dependencies, Qt and licenses, build, style, CI, non-functional requirements
6-17 · 0.8k · 1. Principles
18-110 · 6.5k · 2. Processes and threads
  79-110 · 1.4k · 2.1. IoRuntime: the boundary between the engine and Qt
111-164 · 4.6k · 3. Modules
165-187 · 1.3k · 4. Qt: what we use
188-213 · 1.6k · 5. Third-party libraries
214-240 · 1.9k · 6. Ownership, errors, memory
241-266 · 2.0k · 7. Build
267-276 · 0.8k · 8. Code style
277-291 · 0.9k · 9. CI
292-305 · 0.8k · 10. Non-functional requirements

### internals/02-core.md · 336 lines · 23.1k chars · ≈6.6k tok
Value, Symbol, graph, patch format .hyp (byte for byte), box text, subpatches
8-32 · 1.1k · 1. `Symbol`
33-97 · 4.0k · 2. `Value`
  79-92 · 1.0k · 2.1. Constructors and accessors
  93-97 · 0.2k · 2.2. Construction rules
98-141 · 3.3k · 3. Text representation
  120-141 · 1.0k · 3.1. `to_string(Value)` (Rust `Display`)
142-164 · 1.2k · 4. JSON ⇄ `Value` ("light" values only)
165-187 · 1.3k · 5. Ports, policies, node documentation
188-219 · 2.1k · 6. Graph
220-273 · 4.2k · 7. The patch format `.hyp` (version 2), byte by byte
  225-245 · 1.6k · 7.1. Structure and key order
  246-254 · 0.7k · 7.2. Output format (like `serde_json::to_string_pretty`)
  255-268 · 1.3k · 7.3. Reading
  269-273 · 0.2k · 7.4. Canonical form
274-294 · 1.7k · 8. Box text
295-324 · 3.0k · 9. Subpatches (pure functions of a graph)
325-329 · 0.3k · 10. Time
330-336 · 0.7k · 11. Module tests

### internals/03-engine.md · 408 lines · 34.1k chars · ≈9.7k tok
Scheduler, cascade, Node/Ctx, live edits, subpatches, libraries, the hyd CLI
10-55 · 2.5k · 1. The node API
56-91 · 2.4k · 2. `Ctx`: what a node may do
92-107 · 0.9k · 3. Registry
108-122 · 1.2k · 4. Time and the event queue
123-176 · 3.0k · 5. Cascade (the normative algorithm)
177-207 · 2.4k · 6. Run loops
208-227 · 2.0k · 7. Loading, installing, stubs
228-262 · 3.1k · 8. Live edits (between cascades)
263-271 · 0.8k · 9. Widgets and taps
272-316 · 4.6k · 10. Subpatches, abstractions, `clone`
  276-291 · 1.8k · 10.1. Proxies and hidden nodes
  292-309 · 2.0k · 10.2. Expanding an instance (`expand`)
  310-316 · 0.6k · 10.3. Errors and scopes (for clients)
317-324 · 0.6k · 11. Buses and variables
325-348 · 2.8k · 12. Abstraction libraries
349-368 · 3.8k · 13. The `hyd` CLI
369-379 · 1.6k · 14. Reference generation (`hy::engine::docs`)
380-403 · 1.2k · 15. The test harness `hy::engine::testing`
404-408 · 0.5k · 16. Metrics

### internals/04-protocol-server.md · 306 lines · 34.4k chars · ≈9.8k tok
Protocol v5 (postcard), message catalogue, hub, server, client session
10-17 · 0.6k · 1. Transport
18-55 · 2.4k · 2. Encoding: postcard (normative)
56-146 · 12.2k · 3. Message catalogue
147-158 · 1.4k · 4. Handshake, roles, the lock
159-198 · 4.7k · 5. Requests (the behaviour of `Hub`)
199-221 · 2.1k · 6. Snapshots and diffs
  201-208 · 0.7k · 6.1. Snapshot and diff (pure functions of `hy::protocol`)
  209-215 · 0.8k · 6.2. Sending
  216-221 · 0.6k · 6.3. Scopes
222-233 · 1.4k · 7. Subscriptions and value streams
234-259 · 4.1k · 8. Send queue
  248-259 · 2.9k · 8.1. Slow links (X-41)
260-289 · 2.6k · 9. Client session (`hy::client::Session`)
290-298 · 1.4k · 10. Security
299-306 · 1.0k · 11. Tests

### internals/05-nodes.md · 239 lines · 32.2k chars · ≈9.2k tok
Standard nodes: map of files, subtleties of behaviour, expr, widget states
9-20 · 1.1k · 1. Rules for all nodes
21-46 · 1.9k · 2. Map: file of `src/nodes_std` → nodes
47-56 · 0.8k · 3. Shared helpers (`signal.hpp`)
57-163 · 18.5k · 4. Normative details
  59-71 · 2.7k · 4.1. `io`, `time`, `store`
  72-77 · 0.7k · 4.2. `math`
  78-95 · 2.9k · 4.3. `dsp`
  96-113 · 2.7k · 4.4. `flow`
  114-127 · 2.6k · 4.5. `bus`, `control`
  128-132 · 0.4k · 4.6. `bin`
  133-155 · 3.7k · 4.7. `array`
  156-163 · 2.7k · 4.8. `gen`, `list`, `wave`
164-192 · 4.1k · 5. Widgets: state (`ui_state`) and input (`on_ui`)
193-232 · 4.3k · 6. `expr` and `formula`
233-239 · 1.0k · 7. Reference and tests

### internals/06-editor.md · 357 lines · 88.1k chars · ≈25.2k tok
The Qt Widgets editor: windows, canvas, widgets, palette, inspector, panel
10-38 · 2.7k · 1. Decision: Qt Widgets + our own canvas on `QPainter`
  19-38 · 1.8k · 1.1. Layers and classes
39-53 · 7.6k · 2. Windows
54-64 · 6.1k · 3. Connection and settings
65-92 · 3.5k · 4. Patch canvas: geometry (normative)
93-127 · 6.6k · 5. Canvas: drawing
128-162 · 8.8k · 6. Canvas: gestures and keys
163-202 · 10.3k · 7. Widgets: sizes, drawing, gestures
203-211 · 2.1k · 8. Object palette
212-232 · 13.9k · 9. Inspector
233-237 · 1.2k · 10. Log and devices window
238-250 · 5.7k · 11. Panel (front panel)
251-273 · 7.0k · 12. Menu and shortcuts
274-333 · 8.0k · 13. Themes, fonts, scale
  308-333 · 4.9k · 13.1. The interface style: a technical drawing / block diagram
334-340 · 1.2k · 14. Subpatches in the editor
341-351 · 1.6k · 15. Editor tests
352-357 · 0.9k · 16. Performance and input

### internals/07-python-plugins-devices.md · 290 lines · 58.1k chars · ≈16.6k tok
Python, plugins (C ABI), devices, cameras and CV
7-68 · 9.7k · 1. Python (`hy::python`, the target `HY_WITH_PYTHON`)
  9-21 · 3.7k · 1.1. Embedding
  22-33 · 1.0k · 1.2. The contract engine ⇄ SDK (functions of the module `hydridae` that C++ calls)
  34-44 · 2.3k · 1.3. The `py` node and libraries
  45-59 · 1.7k · 1.4. Converting values
  60-64 · 0.5k · 1.5. Watchdog
  65-68 · 0.3k · 1.6. Tests
69-95 · 4.5k · 2. Plugins (`hy::plugin_api`, the target `HY_WITH_PLUGINS`)
96-104 · 1.2k · 3. Common rules for device nodes (ADR-0006)
105-228 · 32.7k · 4. Devices
  124-138 · 1.1k · 4.1. `ow18b` (OWON OW18B / OW18E / B35T+ / B41T+)
  139-228 · 26.1k · 4.2. `esp32`, `esp32s3`, `blackpill`, `pico2`: a board with firmware made from the patch (
229-242 · 2.1k · 5. sigrok / DSLogic (`hy::io_sigrok`)
243-272 · 5.4k · 6. Cameras, `video`, image processing (`hy::cv`)
  245-252 · 1.1k · 6.1. The frame source `FrameSource`
  253-265 · 2.9k · 6.2. `Image` and processing
  266-272 · 1.4k · 6.3. The `video` widget
273-290 · 2.2k · 7. Testing without hardware (mandatory)

### internals/08-testing-conformance.md · 121 lines · 11.2k chars · ≈3.2k tok
Tests, hyd trace and golden traces, performance, when a change is done
6-13 · 1.0k · 1. Principles
14-27 · 1.0k · 2. Levels
28-77 · 5.4k · 3. Golden traces
  30-65 · 3.6k · 3.1. The command `hyd trace`
  66-70 · 0.4k · 3.2. How they are used
  71-77 · 1.5k · 3.3. Other references
78-86 · 0.5k · 4. Corpus
87-96 · 1.3k · 6. Sanitizers, fuzzing, properties
97-114 · 1.3k · 7. Performance (the preset `perf`, not part of an ordinary `ctest`)
115-121 · 0.5k · 9. When a change is done

### internals/09-changes.md · 59 lines · 16.1k chars · ≈4.6k tok
Register of decisions X-nn

### internals/editor-style.md · 164 lines · 17.6k chars · ≈5.0k tok
The look of the editor: themes, tokens, thicknesses, windows, dimension lines, notes
9-16 · 0.8k · 2. Principles (when in doubt, follow them)
17-164 · 15.9k · 4. Requirements
  19-24 · 0.7k · 4.1. The shell of the main window
  25-32 · 1.2k · 4.2. The menu button and the connection status (`D1`, `D2`, `N6`)
  33-38 · 0.6k · 4.3. The switch Patch | Panel (`D1`)
  39-45 · 0.8k · 4.4. Floating windows (`D3`, `D5`, `D7`)
  46-52 · 0.8k · 4.5. Palette (`D3`, `D4`)
  53-58 · 0.8k · 4.6. Inspector (`D5`)
  59-65 · 0.7k · 4.7. The log is a watermark
  66-73 · 1.2k · 4.8. The panel as a mode of the main window (`N2`, `D7`)
  74-84 · 2.1k · 4.9. Notes on the panel (`N3`, `D8`)
  85-92 · 1.1k · 4.10. Alignment, guides, dimensions (`D6`, `N5`)
  93-121 · 1.6k · 4.11. Themes and colour (`T1`)
  122-164 · 4.3k · 4.12. The drawing language (`V1`, `T1`)

### guide/README.md · 25 lines · 1.6k chars · ≈0.4k tok
The user guide: contents

### TODO.md · 29 lines · 1.7k chars · ≈0.5k tok
Not done and not verified

### adr/0001-engine-client-separation.md · 96 lines · 5.9k chars · ≈1.7k tok
ADR-0001: The engine is separate from the client, all display goes over the network

### adr/0002-execution-model.md · 91 lines · 5.4k chars · ≈1.5k tok
ADR-0002: The execution model

### adr/0003-value-types.md · 105 lines · 4.6k chars · ≈1.3k tok
ADR-0003: The type system `Value`

### adr/0004-patch-format.md · 63 lines · 3.3k chars · ≈0.9k tok
ADR-0004: The patch format and its versions

### adr/0005-python-nodes.md · 70 lines · 3.9k chars · ≈1.1k tok
ADR-0005: Python nodes

### adr/0006-devices.md · 59 lines · 4.2k chars · ≈1.2k tok
ADR-0006: Devices and protocols

### adr/0007-cameras.md · 52 lines · 3.1k chars · ≈0.9k tok
ADR-0007: Cameras and image processing

### adr/0009-subpatches-and-abstractions.md · 128 lines · 9.0k chars · ≈2.6k tok
ADR-0009: Subpatches, abstractions, buses, loops, libraries
8-14 · 0.3k · Context
15-116 · 7.5k · Decision
  17-38 · 1.6k · The execution model: a proxy node and hidden nodes
  39-47 · 0.7k · Arguments
  48-54 · 0.5k · Patch format v2
  55-75 · 1.3k · Abstractions from files and libraries (H-806)
  76-83 · 0.7k · Buses and variables (H-802)
  84-90 · 0.5k · Control nodes (H-803)
  91-95 · 0.3k · `clone` (H-804)
  96-110 · 1.4k · The editor and the server
  111-116 · 0.4k · The reference (H-807)
117-128 · 1.0k · Consequences

### adr/0010-plugins.md · 71 lines · 4.4k chars · ≈1.3k tok
ADR-0010: Plugins: shared libraries with a stable C ABI

### adr/0012-cpp-qt-rewrite.md · 88 lines · 7.3k chars · ≈2.1k tok
ADR-0012: The move to C++/Qt
9-16 · 0.5k · Context
17-76 · 5.3k · Decision
  19-37 · 2.6k · D1–D14
  38-53 · 1.5k · Answers to Q-A…Q-K
  54-70 · 0.9k · The fixed contracts
  71-76 · 0.3k · The source of truth
77-88 · 1.0k · Consequences

### adr/0013-cv-nodes.md · 68 lines · 5.8k chars · ≈1.7k tok
ADR-0013: The set of nodes `cv.*`

### adr/0014-plugin-abi-v2.md · 170 lines · 11.7k chars · ≈3.3k tok
ADR-0014: Plugin C ABI v2
8-22 · 0.8k · Context
23-149 · 9.2k · Decision
  25-30 · 0.4k · Version
  31-66 · 2.4k · Values: `HyValue`
  67-109 · 2.9k · The host and the node type
  110-117 · 0.6k · A node's state survives recreation (the engine, X-29)
  118-135 · 1.6k · Loading, unloading, hot reload
  136-141 · 0.5k · The C++ SDK
  142-149 · 0.7k · Building a plugin
150-158 · 0.6k · Rejected alternatives
159-164 · 0.4k · Limitations
165-170 · 0.4k · Consequences

### devices/dslogic.md · 23 lines · 1.3k chars · ≈0.4k tok
DreamSourceLab DSLogic Plus (a logic analyser)

### devices/ow18b.md · 30 lines · 1.7k chars · ≈0.5k tok
OWON OW18B (a BLE multimeter)

### guide/01-first-steps.md · 85 lines · 3.6k chars · ≈1.0k tok
User guide: start, first patch, panel

### guide/02-how-a-patch-thinks.md · 144 lines · 6.5k chars · ≈1.8k tok
User guide: hot and cold inlets, order, messages, time, loops
5-20 · 0.7k · Values travel along the wires
21-40 · 0.7k · Hot and cold inlets
41-66 · 1.4k · Order: the trigger
67-70 · 0.2k · Depth first
71-97 · 0.8k · Lists are messages
98-113 · 0.3k · Time
114-126 · 0.7k · Loops
127-134 · 0.7k · Order in a large patch
135-138 · 0.2k · When something is wrong
139-144 · 0.4k · If you know Max or Pure Data

### guide/03-logger.md · 53 lines · 2.2k chars · ≈0.6k tok
Tutorial: log readings to a file

### guide/04-sweep.md · 46 lines · 2.4k chars · ≈0.7k tok
Tutorial: measure a curve with SCPI

### guide/05-esp32.md · 45 lines · 2.7k chars · ≈0.8k tok
Tutorial: an ESP32 with a sensor and a light

### guide/06-camera.md · 52 lines · 2.4k chars · ≈0.7k tok
Tutorial: measure with a camera

### guide/07-python.md · 95 lines · 3.2k chars · ≈0.9k tok
Tutorial: your own node in Python

### guide/08-recipes.md · 157 lines · 4.5k chars · ≈1.3k tok
Recipes

### guide/09-editor.md · 76 lines · 3.4k chars · ≈1.0k tok
The editor and the panel

### guide/10-laboratory.md · 76 lines · 3.1k chars · ≈0.9k tok
In the laboratory

### guide/11-troubleshooting.md · 75 lines · 3.6k chars · ≈1.0k tok
When it does not work

### guide/12-heater.md · 54 lines · 2.9k chars · ≈0.8k tok
Tutorial: hold a temperature

### guide/13-steps.md · 62 lines · 2.6k chars · ≈0.7k tok
Tutorial: run an experiment by steps

### guide/14-vibration.md · 43 lines · 2.4k chars · ≈0.7k tok
Tutorial: find a frequency in a signal

### guide/15-library.md · 63 lines · 2.7k chars · ≈0.8k tok
Tutorial: a box of your own

### nodes.md · 3893 lines · 98.9k chars · ≈28.3k tok
Reference of all nodes (generated; do not read whole)
(entry ends at the next entry's start − 1)
9-28 · Categories
29-294 · array: array.deriv@33 array.fft@51 array.from@69 array.get@87 array.integ@106 array.len@124 array.peaks@142 array.resample@161 array.slice@180 array.stats@200 array.tolist@222 collect@240 ring@258 waveform@276
295-1131 · cv: camera@299 cv.absdiff@317 cv.adaptive@336 cv.bgsub@354 cv.bilateral@373 cv.blend@391 cv.blur@410 cv.canny@429 cv.channel@448 cv.circles@466 cv.clahe@484 cv.contours@502 cv.convert@521 cv.corners@539 cv.coverage@557 cv.crop@575 cv.diff@594 cv.dilate@613 cv.draw@632 cv.edges@651 cv.equalize@669 cv.erode@687 cv.flip@706 cv.flow@724 cv.gaussian@742 cv.gray@761 cv.histogram@779 cv.inrange@797 cv.laplacian@815 cv.lines@833 cv.mask@851 cv.match@870 cv.median@889 cv.morph@908 cv.otsu@927 cv.qr@946 cv.resize@964 cv.rotate@984 cv.sharpen@1002 cv.sobel@1021 cv.stats@1039 cv.text@1059 cv.threshold@1077 image.record@1096 image.save@1114
1132-1376 · device: blackpill@1136 ble.scan@1155 esp32@1173 esp32s3@1192 gpio.in@1205 gpio.lines@1217 gpio.out@1235 modbus@1247 ow18b@1255 pico2@1275 scpi@1294 serial@1302 serial.ports@1321 sigrok.capture@1339 sigrok.scan@1359
1377-1589 · dict: dict@1381 dict.from@1402 dict.get@1421 dict.has@1441 dict.keys@1460 dict.len@1478 dict.merge@1496 dict.pairs@1515 dict.remove@1533 dict.set@1552 dict.values@1572
1590-1963 · flow: case@1594 change@1613 counter@1631 for@1651 gate@1673 get@1694 iter@1714 join@1734 pack@1753 pack.bin@1772 receive@1780 route@1800 select@1819 send@1840 trigger@1855 unpack@1876 unpack.bin@1895 uzi@1903 value@1924 while@1944
1964-2063 · gen: gen.phase@1968 gen.sin@1987 gen.square@2006 gen.tri@2026 gen.waveform@2045
2064-2147 · io: bang@2068 csv.read@2088 csv.write@2106 loadbang@2118 print@2136
2148-2360 · list: list.append@2152 list.concat@2171 list.find@2190 list.get@2209 list.len@2228 list.prepend@2246 list.range@2265 list.reverse@2285 list.set@2303 list.slice@2323 list.sort@2343
2361-2958 · math: !=@2365 %@2384 &&@2403 *@2422 +@2441 -@2460 /@2479 <@2498 <=@2517 ==@2536 >@2555 >=@2574 clip@2593 deriv@2613 ema@2631 expr@2650 formula@2668 integ@2686 line@2704 max@2723 mean@2742 median@2761 min@2780 minmax@2799 pid@2819 pow@2841 random@2860 rms@2880 scale@2899 std@2921 ||@2940
2959-3036 · midi: midi.ports@2963 midiin@2982 midiout@3001 midiparse@3013
3037-3177 · net: http.request@3041 http.server@3060 mdns.advertise@3080 mdns.browse@3088 mqtt.pub@3101 mqtt.sub@3120 osc.recv@3134 osc.send@3146 ws.client@3159
3178-3256 · python: lab.ema@3182 lab.sine@3201 lab.stats@3220 py@3239
3257-3302 · store: float@3261 int@3282
3303-3358 · structure: clone@3307 inlet@3315 outlet@3333 p@3351
3359-3402 · time: delay@3363 metro@3384
3403-3774 · ui: bar@3407 button@3419 chart@3437 display@3455 gauge@3467 histogram@3479 knob@3491 led@3510 logic@3522 menu@3534 message@3553 note@3573 number@3581 plot@3600 radio@3612 scope@3631 slider@3643 table@3662 textedit@3674 textlog@3692 toggle@3704 valve@3724 video@3745 xy@3763
3775-3893 · wave: wave.concat@3779 wave.dt@3798 wave.info@3817 wave.samples@3839 wave.slice@3857 wave.times@3877

### guide/nodes/README.md · 358 lines · 18.5k chars · ≈5.3k tok
User guide: all nodes by category and by task; a page for each beside it
31-42 · 0.4k · Start, print and files
43-73 · 1.5k · Widgets
74-100 · 1.4k · Order and routing
101-138 · 2.1k · Numbers
139-147 · 0.2k · Time
148-156 · 0.2k · Memory
157-168 · 0.5k · Signal generators
169-186 · 0.8k · Lists
187-204 · 0.8k · Records (dicts)
205-225 · 1.1k · Arrays and spectra
226-238 · 0.5k · Waveforms
239-260 · 1.3k · Instruments and boards
261-312 · 3.3k · Camera and pictures
313-328 · 0.8k · Network
329-339 · 0.4k · MIDI
340-350 · 0.4k · Python
351-358 · 0.3k · Patches inside patches

total: 44 files · 579.5k chars · ≈166k tok
