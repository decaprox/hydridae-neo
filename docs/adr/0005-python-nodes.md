# ADR-0005: Python nodes

- Status: accepted
- Date: 2026-11-28
- Related questions: Q6

## Context

Nodes with Python code right in the patch are needed, and libraries of nodes in `.py` files with hot reload.
The system has CPython 3.14 with the standard GIL; there is no free-threaded build yet.

## Decision

### Embedding
- CPython is embedded into the engine's process through PyO3 (`hy-python`). A separate process is an option for the future (H-407).
- The Python SDK (`python/hydridae/__init__.py`) is built into the binary and registered as the module `hydridae`
  at start, so `import hydridae` works without installing a package.
- Python never keeps the scheduler waiting for input-output: `@async` is for that.

### The synchronous and asynchronous modes
- **Synchronous by default.** The node is called on the scheduler thread inside the cascade: its outputs
  go on in the same cascade and the same logical time, the order is that of ordinary nodes.
  This is what one expects of "a formula in Python". The price: long code delays all nodes, which
  the diagnostics show as jitter.
- **`@async`**: the call goes to the Python worker thread, the result comes back as an event (a new cascade),
  as for IO nodes (ADR-0002). For the network, waiting, heavy computation.
- While CPython has the GIL only one piece of Python code runs at a time; an asynchronous node that holds
  the GIL for long delays synchronous ones too. Free-threaded CPython lifts this limit without
  changing the model.

### The `py` node (code in the patch)
- The code is in the attribute `code` (an array of strings in the patch, ADR-0004) and is not shown in the node's text.
- Inlets = the positional parameters of the function `fire`: `def fire(x, y)` gives the inlets `x` (hot) and `y` (cold).
  The returned value goes to outlet 0 (`None` — nothing). The number of outlets is `@out N`.
- Optional functions: `setup()` at start, `on_timer(token)`.
- The namespace has `emit(outlet, value)`, `post(text)`, `error(text)`,
  `schedule(ms, token=0)`, `now()`, `bang`, `args`, `attrs`, `state` (a dictionary kept between calls).
- Changing the code recreates the node (the state is reset).

### Libraries (`.py` files)
- Files from the library paths (`hyd serve --lib DIR`, `./libs` by default) are loaded at start.
  A class with the decorator `@hydridae.node` becomes the node type `<file>.<name>`.
- The methods are as for `py`: `fire(self, *inputs)`, `setup(self)`, `on_timer(self, token)`; the helpers are
  `self.emit/post/error/schedule`. Ports come from the decorator (`inlets=`, `outlets=`) or from the signature of `fire`.
- Hot reload: a file is read again when it changes (polled once a second), the nodes of its types are recreated.

### Values
| Hydridae | Python |
|---|---|
| Bang | `hydridae.bang` |
| Bool / Int / Float | `bool` / `int` / `float` |
| Symbol, String | `str` (back: `str` → Symbol) |
| List / Dict | `list` / `dict` |
| Array, Waveform.samples | `numpy.ndarray` (if numpy is present; otherwise `list`) |
| Quantity / Waveform | `hydridae.Quantity` / `hydridae.Waveform` |
| Bytes | `bytes` |
| Image | `numpy.ndarray` H×W(×C), `uint8` |

Arrays are copied once each way; passing without copying comes together with cameras (phase 7).

### Errors
- An exception in Python is an error on the node (the last line) and the full traceback in the log; the engine keeps working.
- An endless loop in a synchronous node stops the scheduler. A watchdog that interrupts Python is
  a future task; until then it is the responsibility of the code's author.

## Consequences

- `+` "Formulas in Python" work like ordinary nodes, without surprises in the order.
- `+` Libraries are ordinary `.py` files, edited in any editor and picked up on the fly.
- `−` Synchronous code and the GIL share time with the scheduler: Python is not for millisecond timing.
