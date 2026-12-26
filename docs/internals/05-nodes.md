# 05. Standard nodes: `hy::nodes_std`

Ports, descriptions and syntax are in `docs/nodes.md` (generated from the code, checked by the test `docs-in-sync`). The code is `src/nodes_std`. This chapter adds what the reference does not show:
emission order, numeric subtleties, error texts, the formats of widget states, the grammar of `expr`.

Sections: 1 rules for all nodes · 2 map of nodes by file · 3 shared helpers · 4 normative details by group ·
5 widgets: state and input · 6 `expr` and `formula` · 7 reference and tests.

## 1. Rules for all nodes

1. The type, the argument syntax (`NodeDoc.args`), aliases, category, description, the names/types/hotness of ports are what `docs/nodes.md` shows
   (`make docs` must give the file without a diff).
2. Emission order is right to left: nodes with several outlets call `emit` for the higher indices first (`trigger`, `unpack`, `array.stats`, `formula`, `minmax`,
   `Choice`: first `item`, then `index`).
3. Arithmetic is always `double`, the result is `Float` (`7 / 2 = 3.5`, `1 / 0 = inf`, `0/0 = NaN`, no error). Use `std::fmin`, `std::fmax`, `std::fmod`, `std::pow`: they have the needed
   semantics of NaN and sign. Do not use `std::min/max`.
4. An input error is `ctx.error("…")` and **a return without emitting**; the next correct input clears the error (`clear_error()`).
5. Appearance attributes (`size`, `label`, `unit`, `decimals`, `color`, `orient`, `persist`) are accepted in `on_attr` with `true`: changing them does not recreate the node.
6. A node does not keep a `Node*`/`Ctx*` longer than the callback; timers only through `ctx.schedule_*`.

## 2. Map: file of `src/nodes_std` → nodes

| File | Nodes |
|---|---|
| `io.cpp` | `print`, `bang` (`b`), `loadbang` |
| `time.cpp` | `metro`, `delay` (`del`) |
| `store.cpp` | `float` (`f`), `int` (`i`) |
| `math.cpp` | `+ - * / % pow min max == != < > <= >= && \|\|` |
| `dsp.cpp` | `scale`, `clip`, `mean`, `rms`, `std`, `median`, `minmax`, `ema`, `pid`, `line`, `random`, `deriv`, `integ` |
| `expr.cpp` | `expr`, `formula` |
| `flow.cpp` | `trigger` (`t`), `route`, `select` (`sel`), `gate` (`switch`), `pack`, `unpack`, `change`, `counter`, `get`, `join` |
| `bus.cpp` | `send` (`s`), `receive` (`r`), `value` (`v`) |
| `control.cpp` | `iter`, `for`, `uzi`, `while`, `case` |
| `bin.cpp` | `pack.bin`, `unpack.bin` |
| `structure.cpp` | `inlet`, `outlet`, `p`, `clone` (their behaviour is in the engine, [03 §10](03-engine.md)) |
| `array.cpp` | `array.len/get/slice/resample/fft/stats/integ/deriv/peaks/tolist/from`, `waveform`, `collect`, `ring` |
| `ui.cpp` | `button toggle number slider knob textedit menu radio display led gauge bar table logic chart plot xy histogram textlog` (+ `video` from `hy::cv`) |
| `dicts.cpp` | `dict`, `dict.get`, `dict.has`, `dict.keys`, `dict.len`, `dict.merge`, `dict.pairs`, `dict.remove`, `dict.set`, `dict.values` |
| `csv.cpp` | `csv.read`, `csv.write` |
| `gen.cpp` | `gen.sin/tri/square/phase/waveform` |
| `lists.cpp` | `list.*`, `wave.*` |
| devices, cameras, Python | the categories `device`, `midi`, `osc`, `net`, `cv`, `python` — chapter [07](07-python-plugins-devices.md) |

Registration: `hy::nodes_std::register(Registry&)` calls `register_io`, `register_time`, `register_math`, `register_flow`, `register_bus`, `register_control`, `register_structure`,
`register_store`, `register_ui`, `register_expr`, `register_dsp`, `register_array`, `register_bin` in this order (the order matters only for overriding names; there are no overrides).

## 3. Shared helpers (`signal.hpp`)

`Data = Scalar(f64) | Samples(vector<double>, optional<Meta{t0, dt, unit}>)`.

- `samples(v)`: `Array` → its values as `double` (no `Meta`); `Waveform` → values + `Meta`; a **non-empty** `List` whose elements are all numbers → the values; otherwise `nullopt`.
- `to_value(samples, meta)`: with `meta` → `Waveform` (`Array::F64`), without → `Array::F64`.
- `map_numeric(v, f)`: a scalar → `Float(f(x))`; an array/waveform/list — element by element, `Meta` is kept.
- `broadcast(operands, f)`: scalars are stretched; all arrays have one length, otherwise the error `array lengths differ: {n} and {m}`; `Meta` comes from the first waveform operand;
  for zero length `f` is called once on zeros to learn the number of outputs.

## 4. Normative details

### 4.1. `io`, `time`, `store`

- `print [prefix]`: policy `Any`; on every input `ctx.post("{prefix}: {to_string(value)}")`, the default prefix is `print`, **the value is printed by `Display`** (02 §3.1: a string in quotes, `bang`, `1.0`, `[1.0 2.0]`).
  This is exactly the line that `hyd run` prints.
- `loadbang`: a `bang` in `on_start` and on any input. `bang`: any input → `Bang`.
- `metro <ms> [@autostart]`: inlets `on/off` (hot), `interval` (cold `Number`). Control: `Bang`, the symbol `start`, a non-zero number — start; `stop`, `0` — stop; anything else is the error
  ``expected bang, start, stop or a number, got `x` ``. **Start**: cancel the timer, `emit(Bang)` at once, `next = now + period`, `schedule_at(next)`. **Tick**: `emit(Bang)`; `next += period`; while `next ≤ now` — `next += period`
  (missed ticks are skipped, no drift); `schedule_at(next)`. The period is at least **100 µs**. The default interval is 1000 ms. `@autostart` starts in `on_start`; a change of `autostart` is applied in place.
- `delay <ms>`: `Bang` — restart the timer (`schedule_in(time)`), `stop` — cancel, a number — set the time and restart; the right inlet is the time. On the timer `emit(Bang)`.
- `float`/`int [initial=0]`: the initial value is a number (otherwise the creation error ``initial value must be a number, got `x` ``); left: `Bang` — emit, a number — store and emit; right (`set`, `Number`) — store without emitting.
  `float` stores `as_f64` → `Float`, `int` stores `to_i64_lossy` → `Int`; a non-number — ``expected a number, got `x` ``.
- `csv.write [path] [@sep ,] [@header a,b,c]`: writes rows to a CSV file on the engine's machine, the pair of `csv.read` (which reads). A list is one row (an array inside it gives its values as cells); a dict is a row in the columns of `@header`, without it — of the keys of the first dict; a list of lists, a list of dicts and a dict of columns (what `csv.read` gives with `@as rows/records/dict`) are many rows. **The file is only appended to**: a node created again (an edited box, a restart) continues the file and does not erase it; the header is written only if the file is new or empty; `clear` erases. Every message is on the disk at once (`flush`): a power cut loses nothing written. `open path` — another file, `close` — let go of it; the folder is created. Numbers are `fmt_display` (no exponent, integers without `.0`), `bool` is 1/0, a cell with the separator, a quote, a newline or a space at an end is quoted (RFC 4180). There are no outlets; the status is "N rows → name". Writing happens on the scheduler thread, like the reading of `csv.read`. In the inspector the "…" of the path is a save dialog on the engine's machine (without the tab This computer).

### 4.2. `math`

The left inlet is hot, the right one cold; the argument is the initial right operand (0 by default; a non-number is the creation error ``operand must be a number, got `x` ``). Left inlet: `Bang` — compute again; a `List` of two numbers — both
operands and compute; a number — the left operand and compute. Comparisons and `&& ||` give `Bool`, the others `Float`. A non-number on the right inlet is the error ``right operand must be a number, got `x` ``; on the left — ``left operand must be a number, got `x` ``;
a list that is not two numbers — ``expected two numbers, got `x` ``. `&&`/`||` are `a != 0 && b != 0` / `||`. A result is `ctx.clear_error()` + `emit(0)`.

### 4.3. `dsp`

- `scale in-lo in-hi out-lo out-hi [@clip]` (defaults `0 1 0 1`): `t = (in-hi == in-lo) ? 0 : (x − in-lo)/(in-hi − in-lo)`; with `@clip` — `t ∈ [0,1]`; the result is `out-lo + t·(out-hi − out-lo)`. Works through `map_numeric` (arrays, waveforms).
  The cold inlets `in-lo…out-hi` change the parameters (a non-number — ``parameter must be a number, got `x` ``). `clip lo hi`: `max(x, lo)`, then `min(·, hi)`.
- The window nodes `mean rms std median minmax [N=10]`: the window is `N ≥ 1` (the argument goes through `max(1.0)` → `int64`); the right inlet changes `N` (the excess is pushed out); `clear`/`reset` empty it; a non-number — ``expected a number, got `x` ``.
  `mean = Σ/len`; `rms = √(Σx²/len)`; `std = √(Σ(x−mean)²/len)` (**population, divided by `len`**); `median` — sorted by `total_cmp`, for an odd length the middle, for an even one the half-sum of the two middle ones;
  `minmax` emits `max` first (outlet 1), then `min` (outlet 0). They emit after **every** input, even if the window is not full yet.
- `ema [alpha=0.1]`: `y = (the first x) | y + α(x − y)`, `α` is clamped to `[0,1]`; `clear`/`reset` forget.
- `pid kp [ki] [kd] [@min] [@max]`: inlets `measurement` (hot), `setpoint`, `kp`, `ki`, `kd` (cold). `reset` zeroes the integral and the memory. The computation on a measurement `x`: `error = setpoint − x`; if there is a previous one:
  `dt = seconds(now) − seconds(t_prev)`, `derivative = dt > 0 ? (error − prev_error)/dt : 0`, otherwise `dt = 0, derivative = 0`; `candidate = integral + error·dt`; `raw = kp·error + ki·candidate + kd·derivative`;
  `out = clamp(raw, min?, max?)`; **the integral is updated only if `out == raw`** (anti-windup). Seconds are `Time::as_millis_f64()/1000`.
- `line [initial=0] [grain-ms=20]`: the input is `target time-ms` (a list of two) or a number (a jump, time 0); `stop` stops; the right inlet is the grain (≥ 1 ms). On input: cancel the timer, `from = value`, `target`, `start = now`, `duration`, then a tick:
  `elapsed = now − start`; if `elapsed ≥ duration` — `value = target`, drop the timer; otherwise `value = from + (target − from)·elapsed/duration`, `schedule_in(grain)`; `emit(value)`.
- `random [lo=0] [hi=1] [@int]`: **the generator is xorshift64\***: `x ^= x >> 12; x ^= x << 25; x ^= x >> 27; state = x; u = double((x · 0x2545F4914F6CDD1D) >> 11) / 2⁵³` (a 64-bit unsigned multiplication with wrapping). The result is `lo + u·(hi − lo)`;
  `@int` → `Int(floor(…))`. The initial state is `|time in ns| | 1` (non-deterministic); the message `seed N` (the list `seed N`) sets the state to `max(|N|, 1)`: **always seed for golden traces**.
  The inlets `lo`, `hi` are cold. Any input on the left (except `seed`) gives a number.
- `deriv`/`integ`: over logical time in seconds. The first input: `deriv` → `0`, `integ` → the current sum (0). Then `deriv = dt > 0 ? (x − prev)/dt : 0`; `integ` — trapezoids: `sum += (x + prev)/2·dt`. `reset`/`clear` — forget.

### 4.4. `flow`

- `trigger <b|f|i|s|l|a|const>…` (`b b` by default): policy `Any`. Outlets are emitted right to left. The conversions take `first` = the first element of a list (an empty list — `Bang`) or the value itself:
  `b` → `Bang`; `f` → `Float(first.as_f64)` or the error ``cannot convert `v` to float``; `i` → `Int(first.to_i64_lossy)` or ``cannot convert `v` to int``; `s` → `Symbol` (a symbol as is, otherwise `to_string`);
  `l` → a list as is, `Bang` → an empty list, otherwise a list of one element; `a` → the value; a constant (any other argument) → itself. If one outlet fails — `ctx.error` and **the node returns**; what was already emitted stays.
  Outlet types: `b`→Bang, `f`→Float, `i`→Int, `s`→Symbol, `l`→List, the rest Any.
- `route <key>…`: `Bang`/not a list: `head = value`, `rest = Bang`; a list: `head = items[0]`, `rest = rest_of(items[1..])`. The first key that matches by `loose_eq` → `emit(i, rest)`, otherwise `emit(n, value)` (the original value). Ports: `in` + an outlet per key (named `to_string(key)`) + `else`.
- `select <value>…`: a match by `loose_eq` → `emit(i, Bang)`, otherwise `emit(n, value)`.
- `gate [outlets=1] [initial=0]` (`switch`): inlet 0 is `control` (cold): `open = clamp(to_i64_lossy, 0, outlets)`, a non-number — ``gate control must be a number, got `x` ``; inlet 1 is `data` (hot): if `open > 0` → `emit(open−1, value)`.
  The outlets are named `1…n`.
- `pack [initial…]` (`0 0` by default): in `on_start` the initial values are put into the slots; the left inlet is hot — a `Bang` on it emits the list of the current slots, a value is put into slot 0 and emitted; the right ones are cold. An empty slot reads as `Int(0)`.
- `unpack [placeholder…]` (2 outlets by default): a list → its elements over the outlets **right to left**, extra ones are dropped; not a list → `emit(0, value)`.
- `change [initial]`: passes a value only if it is **not `loose_eq`** to the previous one (the first — always, unless `initial` is given).
- `counter [min=0] [max]`: `max < min` → the creation error `max must be >= min`. `Bang` → `emit(0, next)`; `next += 1` (int64 wrapping); if `max` is given and `next > max` → `next = min` and `emit(1, Bang)`
  (the order: first the number, then the wrap). `reset` → `next = min`. The right inlet sets `next` (`to_i64_lossy`). Anything else on the left — ``expected bang or reset, got `x` ``.
- `get <key|index>`: dict → the key `Symbol(to_string(key))`; list → `key.as_i64()` (a negative one counts from the end); found → `emit(0, v)`, otherwise `emit(1, the original value)`. The right inlet changes the key.
- `join [sep]`: a list → its elements (`String` as is, otherwise `to_string`) joined with `sep` (a space by default) → `Symbol`; not a list — its text.

### 4.5. `bus`, `control`

- `send [name]` (`s`): inlet 0 → `ctx.send_bus(name, v)`; inlet 1 is the name (`Symbol`/`String` as text, otherwise `to_string`). Without a name — the error `no bus name: give one as an argument or on the right inlet`.
  `receive [name]` (`r`): the only inlet is the cold `name`; `ctx.listen(name)` in `on_start`; `on_named` → `emit(0, v)`; a name on the inlet switches the bus (drop the old one, subscribe to the new one).
  `value <name>` (`v`): the name is required (``a variable name is expected``); `Bang` — `emit(0, var(name) or Int(0))`; anything else — `set_var` without emitting.
- `iter`: policy `Any`; on every input: for every element `emit(1, Int(index))`, then `emit(0, item)`; at the end `emit(2, Bang)`. The elements: a list as is; an array — `Float`; `Bang` — none; the rest — one element.
- `for [start=0] [end=9] [step=1]`: a `Bang`/value on the left starts it; the right inlets `start/end/step` store values. If all three are `Int` it gives `Int`, otherwise `Float`. `step == 0` — the error `step must not be 0`; not numbers — `start, end and step must be numbers`.
  The loop: `i = start; while (step>0 && i≤end) || (step<0 && i≥end)`: an iteration count `> 1 000 000` → the error ``more than 1000000 iterations: check start, end, step`` and leave the loop; `emit(0, i)`; `i = start + step·steps` (from the start, so no drift accumulates). At the end `emit(1, Bang)` (`done`).
- `uzi [count=1]`: a number on the left (not `Bang`) sets `count = max(n,0)` and starts; `Bang` starts; the right inlet is `count`. `count > 1 000 000` — the error ``more than 1000000 iterations``. For `i = 1…count`: `emit(2, Int(i))`, then `emit(0, Bang)`; at the end `emit(1, Bang)`.
- `while [max-iterations=10000]`: inlet 0 (`start`) — `running = true`, `count = 1`, `emit(0, Bang)`; inlet 1 (`cond`): if not `running` — ignore; a false value → `running = false`, `emit(1, Bang)`; a true one with `count ≥ max` → `running = false`, the error
  ``loop stopped after N iterations (limit)``, `emit(1, Bang)`; otherwise `count += 1`, `emit(0, Bang)`.
- `case <pattern>…` (`@all`): patterns: `*` — everything; `<n`, `<=n`, `>n`, `>=n` — a numeric comparison (the text after the prefix is parsed as a `double`); `!=x` — `x` by `parse_atom`; `a..b` — the range `[min,max]` inclusive (both numbers); otherwise equality.
  "Equal" means: numbers — by value; texts (`Symbol`/`String`) — by text; otherwise `==`. The first match → `emit(i, v)` and stop (with `@all` — every match); no match → the last outlet `else`. The port labels are the pattern texts.

### 4.6. `bin`

`pack.bin <format>` / `unpack.bin <format>`: the format is like Python's `struct`: an optional byte order `<` (the default), `>` or `!` (big endian), then codes with an optional repeat: `b B h H i I q Q` (8/16/32/64 bits signed/unsigned), `f` (f32), `d` (f64), `?` (bool), `x` (a padding byte).
Details (repeats, length errors) are in `src/nodes_std/bin.cpp` and the tests.

### 4.7. `array`

The common frame is `ArrayOp`: inlet 0 (`array`, hot, Any) accepts an array, a waveform or a non-empty list of numbers (`samples`); the other inlets are cold numeric parameters (a non-number — ``parameter must be a number, got `x` ``).
`Bang` repeats the last data (no data — silently nothing); another type is the error ``expected an array, waveform or list of numbers, got T``. Success → `clear_error`, an operation error → `ctx.error(text)`. Operations keep `Meta` where it makes sense.

- Indices: a negative one counts from the end; `index(i, len)` = `clamp(i<0 ? len+i : i, 0, len)` (`i` is truncated to `int64`). `array.get <i>`: out of range — the error ``index {i} out of range (length {n})``, it gives a `Float`.
- `array.slice <start> [end]`: `[a, b)` with `b ≥ a`; a `Waveform` gets `t0 + a·dt` (in ns, truncated to `uint64`).
- `array.resample <N>`: `n = max(N,1)`; an empty array — the error `empty array`; `ratio = n > 1 ? (len−1)/(n−1) : 0`; for `i ∈ [0,n)`: `pos = i·ratio`, `k = floor(pos)`, `t = pos − k`, the value is `a + (b − a)·t`, where `a = x[min(k, len−1)]`, `b = x[min(k+1, len−1)]`;
  for a waveform `dt' = dt·ratio`.
- `array.fft [@window hann] [@db]`: the window name is checked on creation (``unknown window `x` (none, hann, hamming, blackman)``); fewer than 2 samples — the error `need at least 2 samples`. The window `w[i]` for `m = max(n,2) − 1`: `none|rect` → 1; `hann` → `0.5 − 0.5·cos(2πi/m)`;
  `hamming` → `0.54 − 0.46·cos(2πi/m)`; `blackman` → `0.42 − 0.5·cos(2πi/m) + 0.08·cos(4πi/m)` (**symmetric** windows, the denominator is `n−1`).
  `gain = max(Σw, ε)`; the FFT of the real series `x·w` (a complex FFT of length `n`, **any** length, not only a power of two — pocketfft); the amplitude is `a_k = |X_k|/gain`, doubled for every `k` except `0` and (for an even `n`) `n/2`;
  the result is `n/2 + 1` samples. With `@db` every sample is `20·log10(max(a, 1e-300))`. For a waveform the output is a waveform over frequency: `t0 = 0`, `dt = 1/(n·dt_in)` (Hz per sample), the unit is `dB` with `@db`, otherwise the original one.
  The test: a sine of amplitude `A` gives `A` at its frequency.
- `array.stats`: empty — the error `empty array`; `mean, rms, min, max, std` (std is population, `/n`); emission right to left (outlet 4 first).
- `array.integ`: the running integral (trapezoids), `dt` from the waveform or 1; `array.deriv`: central differences `(x[b]−x[a])/((b−a)·dt)` with `a = max(i−1,0)`, `b = min(i+1,n−1)`; zeros for `n < 2`.
- `array.peaks [@threshold] [@distance]`: the candidates are the indices `i ∈ [1, n−2]` with `x[i] ≥ threshold && x[i] > x[i−1] && x[i] ≥ x[i+1]`; sorted by descending value (`total_cmp`); taken if the distance to every one already taken is `≥ max(distance,1)`; the result is by ascending index.
  Outlets: `positions` (for a waveform — `i·dt`, otherwise the index), `values`; `values` (1) is emitted first, then `positions` (0).
- `waveform <dt> [@unit]`: `t0 = ctx.wall_time()`. `array.tolist`/`array.from` convert to a `List` of `Float` / to `Array::F64`.
- `collect <N> [@hop H] [@unit]`: accumulates `(logical time, value)`; at the first element it fixes `first_wall = ctx.wall_time()`; when there are `N`: `dt = (t_last − t_first)[s]/(N−1)` (0 for `N = 1`), emits a waveform of the first `N` values
  (`t0 = first_wall`), then drops `hop` elements; `first_wall` is set to the wall time again if the buffer is not empty. `hop` is `N` by default, clamped to `[1, N]`. `clear` empties it.
- `ring <N>`: keeps the last `N` numbers; `Bang` emits an array (the oldest first); `clear` empties it; anything else is the error ``expected a number, bang or clear, got `x` ``.

### 4.8. `gen`, `list`, `wave`

**The generators** `gen.sin`, `gen.tri`, `gen.square`, `gen.phase` take `[freq=1]` (Hz) and the attributes `@rate` (samples per second, 100), `@amp` (1), `@offset` (0), `@phase` 0..1 (the initial phase), `@block N` (0: a number per sample; N: a waveform of N samples, `dt = 1/rate`, every N/rate s), `@autostart`; `gen.square` also has `@duty` 0..1 (the part of the period at 1, 0.5 by default) and a third inlet `duty`. Inlets: 0 — as for `metro` (`bang`/`start`/not zero — start, the first sample at once; `0`/`stop` — stop), `reset` — to `@phase`; 1 — `freq`. They have their own time: the next sample is counted from the previous logical one (no drift), late ones are skipped. The shapes for a phase `p` ∈ [0, 1): sine `sin 2πp`; triangle up from 0 (`4p`, `2−4p`, `4p−4`); square `p < duty ? 1 : −1`; phase — `p` itself; the output is `offset + amp·shape`, the phase grows by `freq/rate` per sample. **`@rate 0`** — no clock: every `bang` gives the value at that moment of logical time (the phase grows by `freq·Δt`). **`gen.waveform`** plays an array, a waveform or a list of numbers (inlet 1) sample by sample: at `1/dt` of the waveform if `@rate` is not given (otherwise 100); `@loop` (1) — round and round, otherwise it holds the last one; `@amp`/`@offset`/`@block` as above; it is silent while there is no data.

**Lists** (`list.*`): inlet 0 is a list (anything else is a list of one), `bang` repeats the last one; the right inlets are cold, initially from the arguments. `list.len`; `list.get <index>` (negative — from the end; outside — an error); `list.set <index> [item]`; `list.slice <start> [end]` (negative ones — from the end, clamped); `list.append [item]`, `list.prepend [item]`; `list.concat` (the other list on the right); `list.reverse`; `list.sort [@desc]` (numbers by value first, the rest by text, stable); `list.find [item]` (the index of the first equal one, −1); `list.range [N=10] [start=0] [step=1]` (a number on the left is N, `bang` uses N from the argument; an integer start and step give integer elements).

**Waveforms** (`wave.*`): the input is a waveform, an array or a list of numbers (an array/list is a waveform with `dt = 1` from the current time). `wave.info` → length, `dt`, duration (s), `t0` (ns), unit (outlets right to left); `wave.samples` → an array without a time base; `wave.times` → an array of the sample times (s from the start); `wave.dt <dt>` — the same samples with another `dt` (to make a waveform of an array); `wave.slice <from> [to]` — a part by time from the start (s), `t0` is shifted; `wave.concat` — with the samples of the other one appended, at the `dt` of the first. Numeric processing of arrays and waveforms is the nodes `array.*` (§4.7).

## 5. Widgets: state (`ui_state`) and input (`on_ui`)

A widget's state is all that a client sees (`UiStates`). The formats are **normative**: the editor reads them without extra requests. The rate is ≤ 30 Hz, see [04 §7](04-protocol-server.md).

| Kind | Ports | `ui_state` | Input (`on_input` / `on_ui`) |
|---|---|---|---|
| `button` | `in`→`bang` | `Int` — the number of presses | any input or `on_ui`: `presses++`, `ui_changed`, `emit(Bang)` |
| `toggle [on]` | `in`→`state:Bool` | `Bool` | input: `Bang` — invert, otherwise `is_truthy`; `on_ui` — `is_truthy`; `emit(Bool)` |
| `number`, `slider`, `knob [initial]` | `in` (hot Any), `set` (cold Any) → `out` (`Int` with `@int`, otherwise `Float`) | `Int`/`Float` — the value | left: `Bang` → emit; a number → set and emit; right — set without emitting; `on_ui` — set and emit. A non-number — ``expected a number or bang, got `x` ``. The value is `clamp(min,max)`, rounded with `@int`. The default range: `slider`, `knob` — `0..1`, `number` — none; the initial value is the argument, otherwise `min`, otherwise 0 |
| `textedit` | `in` → `text:String` | `String` | `Bang` → emit the text; anything else — set it (`String` as is, the rest `to_string`) without emitting; `on_ui` — set and emit |
| `menu`, `radio <item>…` | `in` → `index:Int`, `item:Any` | `Int` — the index | `Bang` — emit the current one again; a number (`to_i64_lossy`) — the index; otherwise look the item up by `loose_eq`, not found — ``no item `x` ``. The index is clamped to `[0, n−1]`; emission: first `item` (outlet 1), then `index` (0) |
| `display`, `table` | `in` (Any, hot, policy `Any`) | the last value (before the first input — `Bang`) | `Bang` is ignored; the value is remembered, `clear_error` |
| `led` | `in` | `Bool` (initially `false`) → then the last value | the same; draws "lit" by `is_truthy` |
| `gauge`, `bar` | `in: Number` | `Float` (initially 0.0) | a non-number — ``expected a number, got `x` `` |
| `chart [series=1..8]` | an inlet per series | a `List` of pairs `[t_array, v_array]` per series (`Array::F64`), thinned to ≤ 1000 points | a number — the point `(t, v)` with `t = seconds(now)`; `clear`; it keeps `span·1.2` seconds and ≤ 20,000 points per series; `@span` (10 by default, ≥ 0.001) |
| `plot` | `in` | `[x_array, y_array]` | an array/waveform (`x = i·dt`)/list of numbers → points; otherwise an error |
| `xy` | `in` | `[x_array, y_array]` | a list `x y` — a point; `clear`; `@points` (1000) — the length of the tail |
| `histogram` | `in` | `[lo:Float, hi:Float, counts:Array::F64]` | a number goes into the window `@window` (10000); an array — replace the window; `clear`; `@bins` (20, ≤ 1000), `@min`/`@max` fix the range; the bucket is `floor((s−lo)/width·bins)`, the last one includes `hi` |
| `textlog` | `in` | a `List` of strings | every input is a line `to_string`; `clear`; `@lines` (100) |
| `logic` | `in` | `Bang` if there is no capture; otherwise a `Dict` `{n:Int, rate:Float, channels:List<Symbol>, rows:List<Array::U8>, ann:List<List[start_frac, end_frac, text]>}` | takes `Digital` or `clear`; anything else — the error ``expected a capture (digital), got T`` |
| `video` | `in` (Image) | see [07 §6](07-python-plugins-devices.md) | |

**Thinning a chart** (`decimate`): with ≤ 1000 points — as is; otherwise `buckets = 500`, `size = ceil(n / buckets)`; from every piece of `size` points the point with the minimum and the point with the maximum `v` are taken and given in time order (so ≤ 1000 points, and the extremes are kept).

**The summary of `logic`** (`logic_summary`): `bins = min(n, 1500)`; for a channel `c` and a column `b` the range of samples is `[b·n/bins, max((b+1)·n/bins, b·n/bins + 1))`; the value is `2` ("switching") if the range has samples that differ from the first, otherwise `0`/`1` by the first.
Annotations: the first 1000, the fractions `start/n`, `end/n` as `Float`, the text.

**Saving a value** (`persist`): a widget with `attrs.persist == true` saves its current value; the format is that of `ui_state` for scalar kinds; on loading the value comes back as the initial one (`args[0]`/the state).

## 6. `expr` and `formula`

The language is `src/expr`, the independent module `hy::expr` without dependencies.

**Lexis.** `#` is a comment to the end of the line; a newline and `;` separate statements (`Sep`); numbers: digits and `.` (a sequence), an optional exponent `e|E[+-]digits`; identifiers: a letter or `_`, then letters/digits/`_`
(Unicode alphanumerics are allowed); `$N`, `$fN`, `$iN`, `$FN`, `$IN` are Max-style inputs (N ≥ 1; otherwise the error ``expected `$1`, `$f1` or `$i1` ``); signs: `== != <= >= && || ** + - * / % ^ < > !`, parentheses, `,`, `?`, `:`, `=` (assignment, unless `==`).
An unknown character is the error ``unexpected `c` `` with its position.

**Grammar** (from the lowest precedence):
```
expr   := or [ '?' expr ':' expr ]                    # conditional, right-associative
or     := and { '||' and }
and    := cmp { '&&' cmp }
cmp    := add [ ('=='|'!='|'<'|'<='|'>'|'>=') add ]    # no chains
add    := mul { ('+'|'-') mul }
mul    := unary { ('*'|'/'|'%') unary }
unary  := ('-'|'!'|'+') unary | power
power  := atom [ ('^'|'**') unary ]                    # ^ is right-associative and weaker than a unary on its right: 2^-1 is allowed; -2^2 = -(2^2)
atom   := number | '$'N | ident [ '(' [ expr { ',' expr } ] ')' ] | '(' expr ')'
```
Constants: `pi`, `e`, `inf`, `nan` (if the identifier has no parentheses and is not an input variable). Everything is computed in `double`; comparisons and logic give `1.0`/`0.0`; `!x` = `x == 0`.

**Functions.** With one argument: `sin cos tan asin acos atan sinh cosh tanh sqrt cbrt abs exp ln log log10 log2 floor ceil round trunc frac sign deg rad db undb`
(`log` = `ln`; `round` — away from zero (like `f64::round`); `frac` — `x − trunc(x)`; `sign` → `1/−1/0`; `db(x) = 20·log10(|x|)`; `undb(x) = 10^(x/20)`).
With two: `atan2 pow hypot fmod step` (`step(edge, x) = x ≥ edge ? 1 : 0`; `fmod` = `%`). `min`, `max` — one argument or more (a `fold` with `INFINITY`/`−INFINITY` through `fmin/fmax`);
`clamp(x, lo, hi) = fmin(fmax(x, lo), hi)`; `lerp(a, b, t) = a + (b − a)·t`. A wrong arity — ``\`name\` takes N argument(s), got M``; an unknown one — ``unknown function `name` ``; `min`/`max` without arguments — ``\`min\` needs at least one argument``.
`FUNCTIONS` is the public list of names for autocompletion.

**Inputs.** The order of the variables: first `$1…$max` (gaps are filled), then the named ones by first appearance; `@in a b c` puts the listed names first. Evaluation allocates no memory (a compiled tree of closures or byte code with a fixed-size stack).

**`Expr`**: `compile(src, order) -> expected<Expr, ParseError{pos, message}>`, `inputs()`, `eval(span<const double>)` (missing inputs are 0). No tokens may be left after the expression: ``unexpected X after the expression``.
**`Program`** (`formula`): statements `name = expression` separated by `;`/a newline; an empty one is the error ``empty formula: write `name = expression` lines``; a statement not of the form `name = …` — ``expected `name = expression` ``.
The inputs are the variables **read before they are assigned**; the outputs are the assigned names in the order of first assignment, except those starting with `_`. Assigned variables can be read in later statements. `eval` gives the values of all outputs.
Errors are printed with the position: `{message} (at {pos})`.

**The nodes.** `expr <formula…>`: the text is the box's arguments joined with a space (`String` as is, otherwise `to_string`); an empty one is the creation error ``formula expected, e.g. `expr x * 2 + 1` ``. Inlets by variable: the first is hot, the others cold,
of type `Any` ("variable `x`: number, array or waveform"); without variables — one hot `bang`. The outlet is `result`. `formula`: the code comes from `@code` (a list of strings) or the arguments; empty → `y = x`; the outlets are the names (`Any`).
Input: a `Bang` on the left one — compute again; a list of numbers on the left inlet with ≥ 2 variables fills the inputs; otherwise `accept`. Operands: no value → `0.0`; a number/array/waveform through `Data`; otherwise the error ``input {i}: expected a number or array, got T``.
The evaluation goes through `broadcast` (element by element, one length). `formula` emits right to left. `on_attr` of `formula` accepts only `size`, `label` (a change of the code recreates the node).

## 7. Reference and tests

- **A help patch is mandatory** for every node (`hyd docs --patches examples/help`); the test `every_node_gets_a_help_patch_that_loads_and_runs` loads the help patch of every type and runs it on the virtual clock without errors. Deliberate exceptions
  (nodes with arguments that cannot be guessed from the syntax: `clone`, `pack.bin`, `unpack.bin`) are listed in the test explicitly. A new node without a reference fails the test.
- Node tests use `Harness` ([03 §15](03-engine.md)). They are in `src/nodes_std/tests`.
- Every rule of section 4 is covered by tests with exact numbers (`pid` on a sequence of measurements with a known answer; `random` with `seed 1` — the first 5 values are known; `array.fft` — a sine of 8 Hz in 128 samples gives amplitude 3 in bin 8).
- `examples/*.hyp` (`hello, panel, language, abstraction, analysis, logic, multimeter, camera, esp32, python`) load without problems (`hyd check`), and those without devices run for 1–3 s of virtual time without errors.
