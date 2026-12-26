# 02. The data core: `hy::core`

The module `src/core` does not depend on Qt, the engine or the network.

Sections: 1 `Symbol` · 2 `Value` · 3 text representation · 4 JSON ⇄ `Value` · 5 ports and policies ·
6 graph · 7 patch format · 8 box text · 9 subpatches · 10 time · 11 tests.

## 1. `Symbol`

An interned immutable string (names, selectors, units).

```cpp
class Symbol {
 public:
  static Symbol intern(std::string_view s);        // thread-safe
  std::string_view view() const noexcept;
  bool empty() const noexcept;
  friend bool operator==(Symbol a, Symbol b) noexcept { return a.p_ == b.p_; }   // pointers
  friend std::strong_ordering operator<=>(Symbol a, Symbol b) noexcept;          // by UTF-8 bytes
 private:
  const std::string* p_;   // an element of the interner; lives until the process ends
};
using Unit = Symbol;
```

- The interner is a hash table with node storage (`std::unordered_set<std::string>` or `std::deque` + an index), protected by
  `std::shared_mutex`: lookup under the shared lock, insertion under the exclusive one. Strings are never freed.
- **Symbols are ordered lexicographically by UTF-8 bytes**. The key order of
  `Dict`, the field order of a patch and the order in the protocol depend on it. `std::string::compare` with `char_traits<char>` compares as
  `unsigned char`, which is what we need.
- `hash` is by pointer. The size of `Symbol` is 8 bytes.

## 2. `Value`

```cpp
using Attrs = std::map<std::string, Value>;            // keys by bytes, like BTreeMap<String, _>

class Value {
 public:
  // The order of the alternatives is the variant number in postcard (chapter 04). DO NOT CHANGE.
  using Variant = std::variant<
      Bang,                                    // 0
      bool,                                    // 1
      std::int64_t,                            // 2  Int
      double,                                  // 3  Float
      Quantity,                                // 4  { double value; Unit unit; }
      Symbol,                                  // 5
      StringPtr,                               // 6  shared_ptr<const std::string>, UTF-8
      ListPtr,                                 // 7  shared_ptr<const std::vector<Value>>
      DictPtr,                                 // 8  shared_ptr<const std::map<Symbol, Value>>
      Array,                                   // 9
      WaveformPtr,                             // 10 shared_ptr<const Waveform>
      DigitalPtr,                              // 11
      ImagePtr,                                // 12
      BytesPtr,                                // 13 shared_ptr<const std::vector<std::uint8_t>>
      Timestamp,                               // 14 { std::int64_t ns_since_epoch; }
      ErrorPtr>;                               // 15 shared_ptr<const ErrorValue>
};
```

Requirements:

- `sizeof(Value) ≤ 24`; copying is O(1) (counter increments), moving is `noexcept`.
- `Array` is `std::variant<F64, F32, I64, U8, Bool>` (numbers 0–4 in the protocol), each alternative holds a
  `shared_ptr<const std::vector<T>>`; for `Bool` the vector is `std::vector<std::uint8_t>` with the values 0/1
  (not `vector<bool>`: NumPy and postcard need a contiguous buffer).
- `Waveform { Timestamp t0; double dt; std::optional<Unit> unit; Array samples; }` — `dt` is in seconds.
- `Digital { Timestamp t0; double samplerate; std::vector<Symbol> channels; std::uint8_t unit_size; BytesPtr data;
  std::optional<std::shared_ptr<const std::vector<Annotation>>> annotations; }`;
  `Annotation { std::uint64_t start, end; Symbol decoder, row; std::string text; }`;
  `sample_count() = data.size() / max(unit_size, 1)`. The bit of channel `c` in sample `i`: `(data[i*unit_size + c/8] >> (c%8)) & 1`.
- `Image { u32 width, height, stride; PixelFormat format; Timestamp timestamp; u64 frame; BytesPtr data; }`;
  `PixelFormat` = `Gray8, Gray16, Rgb8, Bgr8, Rgba8, F32` (numbers 0–5).
- `ErrorValue { std::string message; std::optional<Symbol> source; }`.
- `operator==` is **deep** structural equality: `Float` by `==` (NaN ≠ NaN), `Int(1) ≠ Float(1.0)`,
  `Symbol("a") ≠ String("a")`. The optimization "same pointer → equal" is allowed (it differs only for
  arrays with NaN).

### 2.1. Constructors and accessors

`Value::symbol(sv)`, `string(sv)`, `list(range)`, `error(msg)`; `from(bool/int64/double/Symbol)`. Accessors (exact semantics):

| Function | Result |
|---|---|
| `type_name()` | `"bang" "bool" "int" "float" "quantity" "symbol" "string" "list" "dict" "array" "waveform" "digital" "image" "bytes" "timestamp" "error"` |
| `as_f64()` | `Float`→the value; `Int`→`double(i)`; `Bool`→0/1; `Quantity`→`value`; otherwise `nullopt` |
| `as_i64()` | `Int`→the value; `Bool`→0/1; **`Float` is not converted**; otherwise `nullopt` |
| `to_i64_lossy()` | `Float` and `Quantity`: truncation towards zero with saturation (NaN→0, ±∞→INT64_MAX/MIN); otherwise `as_i64()` |
| `is_number()` | `Int, Float, Bool, Quantity` |
| `is_truthy()` | `Bang`→true; `List`/`Symbol`/`String` — non-empty; the rest — `as_f64() != 0` (non-numeric — false) |
| `loose_eq(a,b)` | both numbers → their `as_f64` are equal; `Symbol` and `String` — equal by text; otherwise `==` |

### 2.2. Construction rules

- An empty `List` is allowed; `Dict` keeps its keys in `Symbol` order.
- Making one value from the "tail" of a list (`rest_of`): 0 elements → `Bang`; 1 → the element itself; ≥2 → `List`.

## 3. Text representation

There are four formatters. They are **different** and must not be mixed: the output of `print`, box text,
saved patches and golden traces depend on them. Every number is printed as "the shortest representation that reads back"
(in C++, `std::to_chars` without a precision: it gives the digits and the decimal exponent; the formatting around them is ours).

Let `exp10` be the decimal exponent of the most significant digit (3 for `1234.5`, −4 for `0.00015`).

| Formatter | Where | Rule for a finite `double` |
|---|---|---|
| **`fmt_display(f64)`** (Rust `{}`) | `<waveform … dt=…s>`, other `format!("{}")` | decimal notation **without an exponent** for any `exp10`; integers without ".0" (`1`, `100000`, `0.0000001`) |
| **`fmt_debug(f64)`** (Rust `{:?}`) | `Value::to_string` for `Float`/`Quantity`/array elements | if `x == 0` or `-4 ≤ exp10 ≤ 15`: decimal notation, integers with ".0" (`1.0`, `1000000000000000.0`, `0.0001`); otherwise an exponent such as `1e16`, `1.5e16`, `9e-5`, `1e-7`, `1.2345678901234568e17` — **without "+" and without leading zeros** in the exponent |
| **`fmt_json(f64)`** (serde_json) | writing a patch | if `-5 ≤ exp10 ≤ 15`: decimal notation, integers with ".0" (`2.0`, `0.00001`, `9900000000000000.0`); otherwise an exponent **with a sign when positive**: `1e+16`, `1.5e-6`, `1e-7`, `1.7976931348623157e+308` |
| **`fmt_json(f32)`** | writing `pos`, `panel.pos/size` | digits are the shortest for `float` (`std::to_chars(float)`); **the thresholds differ**: if `-6 ≤ exp10 ≤ 12` — decimal notation with ".0" (`0.000001`, `1000000000000.0`, `16777216.0`), otherwise an exponent with a sign: `1e-7`, `9.9e-7`, `1e+13`, `3.4e+38`, `1.1754944e-38`; `16777217.0f` is read and written as `16777216.0` |

Special values of `fmt_debug`/`fmt_display`: `NaN` → `NaN`, `inf` → `inf`, `-inf` → `-inf`, `-0.0` → `-0.0` (debug) / `-0` (display).
`fmt_json` accepts no infinities and no NaN: writing a patch with such numbers is an error (`value of type `non-finite float` cannot be stored in a patch`).

> **The normative table is [tests/vectors/number-format.txt](../../tests/vectors/number-format.txt)**: the formatter test must pass every
> line of it. The thresholds of `fmt_json` for `f64` and `f32` differ;
> do not generalize.

### 3.1. `to_string(Value)` (Rust `Display`)

| Value | Text |
|---|---|
| `Bang` | `bang` |
| `Bool` | `true` / `false` |
| `Int` | decimal |
| `Float` | `fmt_debug` |
| `Quantity` | `fmt_debug(value)` + a space + the unit |
| `Symbol` | the text as is |
| `String` | in double quotes by the rules of Rust `{:?}` for `str`: `\" \\ \n \r \t \0` are escaped, other non-printables are `\u{hex}` |
| `List` | elements separated by spaces; a nested `List` is in `[...]` |
| `Dict` | `{k: v, k2: v2}` (in key order) |
| `Array`, length ≤ 16 | `[a b c]`; `I64`/`U8` as integers, `Bool` as `true/false`, `F64`/`F32` as `fmt_debug(double)` (`F32` is first widened to `double`) |
| `Array`, length > 16 | `<array N>` |
| `Waveform` | `<waveform N @ dt=DTs>` (`DT` is `fmt_display`) |
| `Digital` | `<digital C ch × N samples>` (the sign `×` is U+00D7) |
| `Image` | `<image WxH Format>`, `Format` ∈ `Gray8, Gray16, Rgb8, Bgr8, Rgba8, F32` |
| `Bytes` | `<bytes N>` |
| `Timestamp` | `<time NS>` |
| `Error` | `<error: message>` |

## 4. JSON ⇄ `Value` ("light" values only)

Reading (`from_json`):

| JSON | Value |
|---|---|
| `null` | `Bang` |
| `true/false` | `Bool` |
| a number literal without `.`, `e`, `E` that fits into `int64` | `Int` |
| any other number (including `2.0`, `1e0`, an integer outside `int64`, including `uint64`) | `Float` |
| string | **`Symbol`** (strings of a patch are atoms) |
| array | `List` |
| object | `Dict` (keys are `Symbol`) |

Writing (`to_json`): `Bang`→`null`; `Bool`; `Int`; `Float` (finite only); `Symbol` and `String` → a JSON string;
`List`→an array; `Dict`→an object with keys in `Symbol` order. **The other types** (`Quantity, Array, Waveform, Digital, Image, Bytes,
Timestamp, Error`) → the error `value of type `<type_name>` cannot be stored in a patch`.

A consequence that **MUST** be kept: a `String` becomes a `Symbol` after writing and reading (the golden
files rely on it); `Int` and `Float` differ by the syntax of the literal, so JSON parsing **MUST** keep that difference
(numbers must not be read into `QJsonValue`/`double`: the difference between `1` and `1.0` would be lost). Use nlohmann/json
(`is_number_integer` / `is_number_float`) or our own parser.

## 5. Ports, policies, node documentation

```cpp
enum class PortType : std::uint8_t {   // numbers as in the protocol
  Any, Bang, Bool, Int, Float, Number, Quantity, Symbol, String, List, Dict,
  Array, Waveform, Digital, Image, Bytes, Timestamp, Error };           // 0..17
enum class Policy { HotCold, AllReady, Any };                           // strings: "hot_cold", "all_ready", "any"
struct PortSpec { std::string name; PortType ty; bool hot; std::string description; };
struct Ports { std::vector<PortSpec> inlets, outlets; /* + hot()/cold()/outlet() — a builder */ };
struct NodeDoc { std::string name; std::vector<std::string> aliases; std::string category, description, args; };
```

`PortType::coerce(Value) -> std::expected<Value, TypeMismatch>`:

- `Any` accepts everything; an exact type match is accepted;
- `Number` accepts `Int, Float, Bool, Quantity` unchanged;
- `Float` accepts `Int, Bool, Quantity` and **converts to `Float`** (`as_f64`);
- `Int` accepts `Bool` and converts it to `Int(0|1)`; `Float` is **not** converted to `Int`;
- anything else is a mismatch; the value is returned inside the error.

Type names (`name()`): `any bang bool int float number quantity symbol string list dict array waveform digital image bytes timestamp error`.
The field `hot` matters only for inlets under the `HotCold` policy.

## 6. Graph

```cpp
struct NodeId { std::uint32_t v; };                      // transparent in serde/postcard: just a u32
struct PortRef { NodeId node; std::uint16_t port; };     // ordered by (node, port)
struct PanelPlacement { std::array<float,2> pos, size; };
struct Connection { PortRef from, to; std::uint32_t order; };
struct NodeDef { NodeId id; std::string ty; std::vector<Value> args; Attrs attrs;
                 std::array<float,2> pos; std::optional<PanelPlacement> panel; std::optional<Graph> sub; };
```

`Graph` (a value, copied whole; undo keeps copies):

- holds nodes by `NodeId` (an ordered container), the list of connections and `next_id` (starts at 1).
- `add_node(def)` assigns `id = max(next_id, 1)`, `next_id = id + 1`; **ids are not reused** within a graph.
- `insert_node(def)` inserts with a given id (loading a patch); a duplicate is `DuplicateNode`; `next_id = max(next_id, id+1)`.
- `remove_node(id)` removes the node and all its connections.
- `connect(from, to)`: both nodes must exist (otherwise `NoNode`); a duplicate pair is `DuplicateConnection`; `order` =
  (the largest `order` among the connections of the same outlet) + 1, or 0 if there are none. Port numbers are **not** checked (only the engine knows them).
- `insert_connection(c)` — the same, but with a given `order`.
- `disconnect(from, to)` — removes; if there is none — `NoConnection`.
- `reorder(from, to, index)`: rebuilds the order of the outlet's targets (the target moves to position `min(index, n)`), then
  renumbers the connections of this outlet `0..n`.
- `set_order(from, to, order)` — assigns without renumbering.
- `outgoing(from)` — the connections of an outlet, sorted by `(order, to)`.
- `sorted_connections()` — by `(from, order, to)`; this is the canonical order for writing and for the routing table.
- `retain_connections(pred)` — removes, returns the removed ones.

`NodeDef::text()` is the box text: `format_box(ty, args, attrs without HIDDEN_ATTRS)`; `HIDDEN_ATTRS = {"code", "size"}`.

Graph errors: `no node #N`, `node #N already exists`, `connection already exists`, `no such connection`.

## 7. The patch format `.hyp` (version 2), byte by byte

The code is `src/core/patch.cpp`; the decisions are ADR-0004 and ADR-0009. The file is UTF-8 JSON, indented by 2 spaces, with a newline at the end.
Writing **MUST** be canonical byte for byte (checked on the whole corpus: [08](08-testing-conformance.md)).

### 7.1. Structure and key order

```
{                                         // PatchFile
  "format": "hydridae.patch",
  "version": 2,
  "meta": { "name": "", "description": "", ["args": "…" — only if not empty,] "saved_with": "" },
  "nodes": [ NodeFile… ],                 // by ascending id; the key is always present, even for []
  "connections": [ { "from": [node, port], "to": [node, port], "order": n }… ],   // by (from, order, to); the key is always present
  ["panel": { "size": [w, h] }],          // only if set
  ["presets": [ { "name": "…", "values": [ { "node": [id…], "value": V }… ] }… ]]   // X-43: only if not empty
}
NodeFile: { "id": u32, "type": "…", ["args": [...] — if not empty], ["attrs": {…} — if not empty, keys by bytes],
            "pos": [x, y], ["panel": { "pos": [x,y], "size": [w,h] }], ["patch": { "nodes": […], "connections": […] } — a subpatch] }
```

**Presets** (X-43): named sets of the values of the document's input widgets (`toggle`, `valve`, `number`, `slider`, `knob`, `textedit`, `menu`, `radio`), in order of creation. `node` is the path of ids from the document: `[id]`, or `[p, id]` inside the subpatch `p` (the first copy of a clone); `value` is the widget's `ui_state`; the string of a text field is a symbol in the file (the same for the widget). Values inside a preset go by ascending path.

`from`/`to` are two-element arrays `[node, port]`. A subpatch has the same form (`nodes`, `connections`), recursively; the `id`s inside are
their own space. Multi-line code is stored as an array of strings (it is the attribute `code` with a list of strings, an ordinary `List` of values).

### 7.2. Output format (like `serde_json::to_string_pretty`)

- Indent of 2 spaces; one space after `:`; every array element is on its own line (`"pos": [\n  40.0,\n  40.0\n]`);
  an empty array and object are `[]` and `{}`.
- Strings: `"` `\\` and control characters < 0x20 are escaped (`\b \f \n \r \t`, the others `\u00xx` with lowercase hex digits);
  the rest is as is in UTF-8 (including non-ASCII and DEL).
- Numbers: integers are decimal; `f64` — `fmt_json(f64)`; `f32` (`pos`, `panel`) — `fmt_json(f32)`; they must be finite.
- The writer is **our own** (~150 lines), not `nlohmann::dump`: that one has other rules for exponents and for formatting `f32`.

### 7.3. Reading

- Parsing allows any whitespace; unknown fields are an error (`deny_unknown_fields`): an unknown field in `PatchFile`, `NodeFile`, `meta`,
  `panel`, `connections[i]`, `patch`.
- Required fields: `format` (== `"hydridae.patch"`, otherwise `not a hydridae patch (format field is …)`), `version` (an integer ≥ 1, otherwise
  `missing or invalid version`), for a node `id`, `type`, `pos`; for a connection `from`, `to`, `order`. Optional: `meta`, `nodes`,
  `connections`, `panel`, `args`, `attrs`, `patch`.
- A version newer than the supported one (`> 2`) → the error `patch version N is newer than supported version 2`; **no attempt to guess**.
- Migrations: an array of functions `v(N)→v(N+1)` over JSON; the chain is applied up to `VERSION`; `version` is updated after each one. Now
  the only migration, `v1→v2`, is the identity. Saving always uses the latest version. A v1 file is read and saved as v2.
- An unknown **node type** does not break loading (the engine makes a stub, chapter 03); `args`/`attrs` are kept as they are.
- Graph errors during loading (`DuplicateNode`, a connection to a missing node, a duplicate connection) are a load error.
- A widget's saved value gets into the patch only with `attrs.persist == true` (decided by the engine, not `core`).

### 7.4. Canonical form

`Patch::to_json_string(Patch::from_json_str(s))` **MUST** return `s` unchanged for any file written by the editor or `hyd fmt`.
`hyd fmt` rewrites a file in canonical form; `hyd fmt --check` checks whether it is canonical.

## 8. Box text

`BoxText { std::string ty; std::vector<Value> args; Attrs attrs; }`, `parse_box(text) -> expected<BoxText, TextError>`,
`format_box(ty, args, attrs)`.

Tokenization (by Unicode characters):
1. Whitespace separates words. A word that starts with `"` is a string up to the closing `"`; inside it `\n`→LF, `\t`→TAB,
   `\x` for any other `x` → `x` itself; no closing quote → `UnterminatedString`. The result is `Value::String`.
2. Otherwise a word is the longest sequence of non-space characters; if it starts with `@` it is the attribute `@name`
   (`@` without a name is `EmptyAttr`), otherwise an atom.
3. An atom (`parse_atom`): an `int64` integer by the rules of `str::parse::<i64>` (a sign `+`/`-` and digits are allowed; no `_`, no spaces)
   → `Int`; otherwise, if the first character is a digit, `-`, `+` or `.`, and the whole word parses as a `double` (`1.`, `.5`, `1e3`, `+2.5`) and
   the result is finite → `Float`; `true`/`false` → `Bool`; otherwise `Symbol`. So `inf`, `nan`, `+inf`, `-nan` are symbols.

Parsing a box: the first atom is the type (its `to_string` text; if `@attr` comes first or there is nothing — `Empty`); then the arguments up to the first `@`;
then pairs `@name values…`: zero values → `true`, one → that value, several → a `List`. For a repeated attribute the last one wins.

`format_box`: the type; then the arguments separated by spaces; then the attributes in key order: ` @name` and, if the value ≠ `Bool(true)`, ` value`.
An atom is printed so: `String` — in quotes with `" \ \n \t` escaped; a `Symbol` that is empty or has spaces — as a quoted string;
`List` — the elements separated by spaces (recursively); the rest — `to_string`. `parse_box(format_box(x)) == x` up to whitespace.

## 9. Subpatches (pure functions of a graph)

Constants: `INLET = "inlet"`, `OUTLET = "outlet"`, `SUBPATCH = "p"`.

- **`interface(g)`** — the `inlet` nodes and the `outlet` nodes of the graph, each list sorted by `(pos[0] in float total order, id)`.
  Use `std::strong_order(float,float)` (IEEE totalOrder).
- **`ports(g)`**: for every `inlet` with index `k`, a port that is hot, or cold if `attrs["cold"]` is truthy; its name is the first
  argument (`Symbol`/`String`), otherwise `in{k}`; the type is `Any`. Outlets are the same with the name `out{k}`.
- **`Subst(args, instance)`** with the fields `index = 1`, `count = 1`, `missing: set<size_t>`. Tokens inside a text (starting with `#`):
  - `#N` (digits, N ≥ 1) → the argument `args[N-1]`; if there is none → `Int(0)` and `missing += N`;
  - `#0` → `Int(instance)` (unique to the instance; for local bus names);
  - `#i` → `Int(index)`, `#n` → `Int(count)` — **only as a whole word**: the next character is neither a letter nor a digit (`#number` is not `#n`);
  - otherwise `#` stays an ordinary character.
  `apply(Value)`: `Symbol` — by its text; `String` — by its text, the result stays a `String`; `List` — recursively; the rest unchanged. By text means:
  no `#` → unchanged; the whole text equals one token → the value itself (the type is kept: `#1` → `Int(5)`); otherwise substitution into the
  string through `plain(value)` (`Symbol`/`String` — their text, the rest — `to_string`) → `Symbol`.
  `apply_attrs` substitutes in every attribute **except** `HIDDEN_ATTRS` (code is text in another language, `# a comment` is not an argument).
- **`encapsulate(g, ids)`** — "selection → subpatch"; the result is the id of the new node `p`. The algorithm (normative):
  1. `sel` = those of `ids` that exist; empty → the error `nothing selected`.
  2. `conns = g.sorted_connections()`. The inner graph gets copies of the nodes of `sel` (with their ids) and the connections with both ends inside.
  3. `min_x` = the minimum `pos.x` over `sel`; `min_y`, `max_y` — over `pos.y`.
  4. `targets` are the distinct inner destination ports of external connections (by `to`), `sources` are the distinct inner source ports
     of connections going out; both lists are sorted by `(the node's x in total order, PortRef)`.
  5. For every `target` an `inlet` node is added at `(x of the target node, min_y − 60)` with the connection `inlet:0 → target`;
     for every `source` an `outlet` at `(x of the source node, max_y + 60)` with the connection `source → outlet:0`.
  6. The port order of the new node comes from `interface(inner)` (the indices of `inlet`/`outlet` in it).
  7. The new node `p`: type `p`, no arguments, `pos = (min_x, min_y)`, `sub = inner`. The nodes of `sel` are removed from `g`, `p` is added (`add_node`).
  8. External connections are reattached to `p`, keeping `order`: incoming — the same `from`, `to = (p, inlet index)`; outgoing — `from = (p, outlet index)`,
     the same `to`.

## 10. Time

- `Timestamp` is `int64` nanoseconds UTC since the Unix epoch; `Timestamp::now()`, `add_nanos` with saturation.
- The scheduler's logical time `Time` (`uint64` ns since the start) is defined in `hy::engine`; it does not get into `Value`.

## 11. Module tests

`src/core/tests/`: `symbol` (interning), `value` (implicit conversions, `loose_eq`, `to_string`, the JSON mapping), `ports` (the rules of
`coerce`), `graph` (ids are not reused, fan-out order, `reorder`, removing a node), `patch` (a byte-for-byte round trip of the sample from
`ADR-0004`, loading values and ids, migrations, `TooNew`, an unknown field), `text` (atoms, `parse_box`/`format_box`, errors),
`subpatch` (the interface from left to right, a cold `inlet`, substitutions, `encapsulate`). Also: number formatters on the boundary
values of section 3; writing a patch with `f32` coordinates (`16777217.0`, `0.1`, `1e-5`, `3.4e38`); refusal of `NaN`.
