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

### internals/06-editor.md · 357 lines · 87.9k chars · ≈25.1k tok
The Qt Widgets editor: windows, canvas, widgets, palette, inspector, panel
10-38 · 2.7k · 1. Decision: Qt Widgets + our own canvas on `QPainter`
  19-38 · 1.8k · 1.1. Layers and classes
39-53 · 7.6k · 2. Windows
54-64 · 6.1k · 3. Connection and settings
65-92 · 3.5k · 4. Patch canvas: geometry (normative)
93-127 · 6.4k · 5. Canvas: drawing
128-162 · 8.8k · 6. Canvas: gestures and keys
163-202 · 10.3k · 7. Widgets: sizes, drawing, gestures
203-211 · 2.1k · 8. Object palette
212-232 · 13.9k · 9. Inspector
233-237 · 1.2k · 10. Log and devices window
238-250 · 5.7k · 11. Panel (front panel)
251-273 · 6.9k · 12. Menu and shortcuts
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

### internals/08-testing-conformance.md · 121 lines · 10.5k chars · ≈3.0k tok
Tests, hyd trace and golden traces, performance, when a change is done
6-13 · 0.8k · 1. Principles
14-27 · 1.0k · 2. Levels
28-77 · 4.9k · 3. Golden traces
  30-65 · 3.6k · 3.1. The command `hyd trace`
  66-70 · 0.4k · 3.2. How they are used
  71-77 · 0.9k · 3.3. Other references
78-86 · 0.5k · 4. Corpus
87-96 · 1.3k · 6. Sanitizers, fuzzing, properties
97-114 · 1.3k · 7. Performance (the preset `perf`, not part of an ordinary `ctest`)
115-121 · 0.5k · 9. When a change is done

### internals/09-changes.md · 58 lines · 15.7k chars · ≈4.5k tok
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

### guide/README.md · 24 lines · 1.4k chars · ≈0.4k tok
The user guide: contents

### TODO.md · 28 lines · 1.5k chars · ≈0.4k tok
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

### nodes.md · 3891 lines · 98.8k chars · ≈28.2k tok
Reference of all nodes (generated; do not read whole)
(entry ends at the next entry's start − 1)
7-26 · Categories
27-292 · array: array.deriv@31 array.fft@49 array.from@67 array.get@85 array.integ@104 array.len@122 array.peaks@140 array.resample@159 array.slice@178 array.stats@198 array.tolist@220 collect@238 ring@256 waveform@274
293-1129 · cv: camera@297 cv.absdiff@315 cv.adaptive@334 cv.bgsub@352 cv.bilateral@371 cv.blend@389 cv.blur@408 cv.canny@427 cv.channel@446 cv.circles@464 cv.clahe@482 cv.contours@500 cv.convert@519 cv.corners@537 cv.coverage@555 cv.crop@573 cv.diff@592 cv.dilate@611 cv.draw@630 cv.edges@649 cv.equalize@667 cv.erode@685 cv.flip@704 cv.flow@722 cv.gaussian@740 cv.gray@759 cv.histogram@777 cv.inrange@795 cv.laplacian@813 cv.lines@831 cv.mask@849 cv.match@868 cv.median@887 cv.morph@906 cv.otsu@925 cv.qr@944 cv.resize@962 cv.rotate@982 cv.sharpen@1000 cv.sobel@1019 cv.stats@1037 cv.text@1057 cv.threshold@1075 image.record@1094 image.save@1112
1130-1374 · device: blackpill@1134 ble.scan@1153 esp32@1171 esp32s3@1190 gpio.in@1203 gpio.lines@1215 gpio.out@1233 modbus@1245 ow18b@1253 pico2@1273 scpi@1292 serial@1300 serial.ports@1319 sigrok.capture@1337 sigrok.scan@1357
1375-1587 · dict: dict@1379 dict.from@1400 dict.get@1419 dict.has@1439 dict.keys@1458 dict.len@1476 dict.merge@1494 dict.pairs@1513 dict.remove@1531 dict.set@1550 dict.values@1570
1588-1961 · flow: case@1592 change@1611 counter@1629 for@1649 gate@1671 get@1692 iter@1712 join@1732 pack@1751 pack.bin@1770 receive@1778 route@1798 select@1817 send@1838 trigger@1853 unpack@1874 unpack.bin@1893 uzi@1901 value@1922 while@1942
1962-2061 · gen: gen.phase@1966 gen.sin@1985 gen.square@2004 gen.tri@2024 gen.waveform@2043
2062-2145 · io: bang@2066 csv.read@2086 csv.write@2104 loadbang@2116 print@2134
2146-2358 · list: list.append@2150 list.concat@2169 list.find@2188 list.get@2207 list.len@2226 list.prepend@2244 list.range@2263 list.reverse@2283 list.set@2301 list.slice@2321 list.sort@2341
2359-2956 · math: !=@2363 %@2382 &&@2401 *@2420 +@2439 -@2458 /@2477 <@2496 <=@2515 ==@2534 >@2553 >=@2572 clip@2591 deriv@2611 ema@2629 expr@2648 formula@2666 integ@2684 line@2702 max@2721 mean@2740 median@2759 min@2778 minmax@2797 pid@2817 pow@2839 random@2858 rms@2878 scale@2897 std@2919 ||@2938
2957-3034 · midi: midi.ports@2961 midiin@2980 midiout@2999 midiparse@3011
3035-3175 · net: http.request@3039 http.server@3058 mdns.advertise@3078 mdns.browse@3086 mqtt.pub@3099 mqtt.sub@3118 osc.recv@3132 osc.send@3144 ws.client@3157
3176-3254 · python: lab.ema@3180 lab.sine@3199 lab.stats@3218 py@3237
3255-3300 · store: float@3259 int@3280
3301-3356 · structure: clone@3305 inlet@3313 outlet@3331 p@3349
3357-3400 · time: delay@3361 metro@3382
3401-3772 · ui: bar@3405 button@3417 chart@3435 display@3453 gauge@3465 histogram@3477 knob@3489 led@3508 logic@3520 menu@3532 message@3551 note@3571 number@3579 plot@3598 radio@3610 scope@3629 slider@3641 table@3660 textedit@3672 textlog@3690 toggle@3702 valve@3722 video@3743 xy@3761
3773-3891 · wave: wave.concat@3777 wave.dt@3796 wave.info@3815 wave.samples@3837 wave.slice@3855 wave.times@3875

total: 43 files · 559.3k chars · ≈160k tok
