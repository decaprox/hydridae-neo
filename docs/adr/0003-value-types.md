# ADR-0003: The type system `Value`

- Status: accepted
- Date: 2026-11-28

## Context

Connections carry both small messages (bang, numbers) and heavy data: waveforms from a multimeter,
DSLogic Plus captures (16 channels, millions of samples), camera frames. Heavy data must not be copied
on fan-out. The types have to be serialized both to the patch (JSON) and to the protocol (postcard).

## Decision

### The enumeration

```rust
pub enum Value {
    Bang,
    Bool(bool),
    Int(i64),
    Float(f64),
    Quantity(Quantity),          // f64 + a unit of measurement
    Symbol(Symbol),              // an interned string: names, message selectors
    String(Arc<str>),
    List(Arc<[Value]>),
    Dict(Arc<BTreeMap<Symbol, Value>>),
    Array(Array),                // a typed array, see below
    Waveform(Arc<Waveform>),
    Digital(Arc<Digital>),
    Image(Arc<Image>),
    Bytes(Arc<[u8]>),
    Timestamp(Timestamp),        // wall clock, UTC, ns
    Error(Arc<ErrorValue>),
}
```

- `Clone` of any `Value` is O(1): everything heavy is behind an `Arc`. Values are immutable;
  a change goes through copy-on-write (`Arc::make_mut`) when the node owns the only reference.
- `Array` is `enum Array { F64(Arc<[f64]>), F32(Arc<[f32]>), I64(Arc<[i64]>), U8(Arc<[u8]>), Bool(Arc<[bool]>) }`.
  The set is extended as needed.

### Units of measurement
- `Quantity { value: f64, unit: Unit }`, `Unit` is for now just an interned symbol (`"V"`, `"mA"`, `"Ω"`, `"°C"`).
  There is no dimensional analysis in v1. The multimeter (OW18B) gives a `Quantity`, an indicator labels itself.
- `Waveform` and ports carry a unit too.

### Heavy types

```rust
pub struct Waveform { t0: Timestamp, dt: f64 /* s */, unit: Option<Unit>, samples: Array }

pub struct Digital {               // a format close to libsigrok's logic packets
    t0: Timestamp,
    samplerate: f64,               // Hz
    channels: Vec<Symbol>,         // channel names (D0..D15)
    unit_size: u8,                 // bytes per sample: 1, 2 (DSLogic Plus, 16 ch.), 4
    data: Arc<[u8]>,               // packed samples
    annotations: Option<Arc<[Annotation]>>, // results of decoders
}

pub struct Image {
    width: u32, height: u32, stride: u32,
    format: PixelFormat,           // Gray8, Gray16, Rgb8, Bgr8, Rgba8, F32
    timestamp: Timestamp, frame: u64,
    data: Arc<[u8]>,
}
```

- They are passed to Python through the buffer protocol without copying (a NumPy view, `cv2` works with it directly).

### Time
- Values hold only the **wall clock** (`Timestamp`, UTC ns): what goes to recordings and charts.
- The scheduler's logical time (`Time`, ADR-0002) is internal and does not get into `Value`.
  A node can get the current wall clock of the event from `ctx`.

### Errors
- An error of a node is first of all the **status of the node** (seen in the client) and a record in the log.
- IO nodes for which errors are expected (instruments, network) have an additional outlet `error`
  that gets a `Value::Error`. Error handling nodes can be built as usual.
- An `Error` value does not "infect" computation: arithmetic on an `Error` is a type error of the node.

### Port types and conversions
- `PortType`: `Any`, a specific type (`Float`, `Waveform`, …), a union (`Number = Int | Float | Quantity`).
- The editor highlights connections of incompatible ports but does not forbid them (as in Max).
- Implicit conversions in the engine (only these):
  `Int → Float`, `Bool → Int`, `Bool → Float`, `Quantity → Float` (the unit is dropped).
- Everything else is explicit, by nodes (`int`, `tosymbol`, `fromsymbol`, `unpack`, …). If an inlet gets
  a type that is not converted, the node shows a type error and the cascade goes on.

### Arithmetic
- Arithmetic nodes (`+ - * / % pow min max`) always compute in `f64` and give a `Float`, even for
  two integers: `7 / 2 = 3.5`. Division by zero follows IEEE 754 (`inf`/`NaN`), without an error.
- `Int` stays where an integer is meant: `counter`, `int`, `trigger i`, indices, integer literals in arguments.

### Serialization
- `serde` for all types. The patch (JSON) holds only "light" values and small arrays
  (the contents of tables, arguments). Heavy values do not get into the patch.
- In the protocol heavy types go by the channel `data`/`video` (ADR-0001), decimated.

## Consequences

- `+` Fan-out of heavy data is free, and data go between threads without copying.
- `+` The same types are in the engine, the protocol and Python.
- `−` `Value` is rather large (`size_of` ~24–32 bytes); this is acceptable.
- `−` Without dimensional analysis units are only labels. Reconsider if conversion (mV → V) is needed.
