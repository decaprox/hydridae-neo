# Tutorial: your own node in Python

When a chain of nodes gets long, or there is no node for what you need, write one. You will make a node that measures the frequency of a signal.

Open [03-python.hyp](../../examples/guide/03-python.hyp).

![A sine wave goes into the py node, the frequency comes out](images/python.png)

<!-- trace: examples/guide/03-python.hyp 2000 -->
```text
Hz: 2.0
Hz: 2.0
Hz: 2.0
```

## The shortest node

Press `N` and type `py to_kelvin`. Middle-click the box: the editor opens. Write this and press `Esc`, which applies it:

```python
def fire(celsius):
    return celsius + 273.15
```

- The parameters of `fire` are the inlets. The first is hot, the others are cold.
- What it returns goes to the outlet. `None` sends nothing.

## With a memory

The frequency meter has to remember the previous sample and the time of the last crossing:

```python
def setup():
    state["last_x"] = None
    state["last_t"] = None

def fire(x):
    before, state["last_x"] = state["last_x"], x
    if before is None or not (before < 0 <= x):
        return None  # nothing goes out
    t, state["last_t"] = state["last_t"], now()
    if t is not None:
        return 1 / (now() - t)
```

- `setup` runs once, when the node starts.
- `state` is a dictionary of this node.
- `now()` is the time in seconds. Use it and not `time.time()`: it is exact even when the computer is busy.

## What else there is

| Write | It does |
|---|---|
| `emit(1, x)` | sends `x` from outlet 1; put `@out 2` into the box to have two outlets |
| `print(x)` | writes to the log |
| `error("no reference")` | marks the node as being in error |
| `schedule(500)` | calls `on_timer(token)` after 500 ms |
| `args`, `attrs` | the arguments and the `@attributes` of the box |

Arrays come as NumPy arrays if NumPy is installed, images too, as in OpenCV.

An exception does not stop the patch. Its last line is shown on the node and the whole of it goes to the log.

## Do not block

While `fire` runs, the whole patch waits. A calculation of a millisecond is fine. For anything slow, a file from the network or a large model, add `@async` to the box: the node works on another thread and its answer comes later. Never call `time.sleep`; use `schedule`.

## Packages

Make a virtual environment with the same Python the engine has, install what you need, and choose the folder in **Settings → Engine** (`Ctrl+,`):

```bash
python3 -m venv ~/hydridae-venv
```

```bash
~/hydridae-venv/bin/pip install numpy scipy
```

It takes effect when the engine starts again.

## A node for every patch

A `py` box belongs to its patch. To use a node in many patches, put it into a file in a library folder. This is `lab.py`:

```python
import hydridae

@hydridae.node(description="Degrees Celsius to kelvin")
class kelvin(hydridae.Node):
    def fire(self, celsius):
        return celsius + 273.15
```

Now `lab.kelvin` is a node like any other, with a place in the palette. When you save the file, the engine reads it again within a second. The folder `libs` where the engine starts is searched by itself; add others in **Settings → Engine** or with `--lib`. A larger example is [libs/lab.py](../../libs/lab.py).
