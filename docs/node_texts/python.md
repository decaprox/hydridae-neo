# py
> A box with your own Python code inside.
Click the box and write the code in the inspector. The parameters of `fire` are the inlets, what it returns goes to the outlet. A box with `def fire(volts, amps)` has two inlets.

```python
def fire(volts, amps):
    return volts * amps
```

`setup()` runs once at the start, `state` keeps things between calls, `emit(outlet, value)` sends to any outlet, `post(text)` writes to the log, `schedule(ms, token)` calls `on_timer(token)` later. The tutorial is [Python in a patch](../07-python.md).

arg: name | | the title on the box, `name` in the code
arg: args… | | the list `args` in the code
attr: out | 1 | how many outlets
attr: async | off | run on a separate thread: for code that takes longer than a few milliseconds
tip: Never wait inside `fire`: no `time.sleep`, no request to a server. The whole patch would stand still. Use `schedule`, or `@async`.
tip: An error does not stop the patch. The box turns red, and the log has the line of the code.
tip: numpy arrays work: an array comes in as an `ndarray`, a picture as an `ndarray` in the order blue, green, red.
see: expr, formula, lab.sine, lab.stats

# lab.ema
> Smooths a signal; an example of a node written in Python.
It does what `ema` does, in a few lines of `libs/lab.py`. Take it as a pattern for your own nodes: a function or a class with `@hydridae.node` in a file of your library is a box in every patch.

arg: alpha | 0.1 | how much a new value counts, 0 to 1; also the right inlet
tip: For real work take `ema`: it does the same without Python.
see: ema, lab.sine, lab.stats, py

# lab.sine
> A sine by the clock, one sample for each bang; an example of a node in Python.
It shows how a Python node reads the logical time. A `metro` gives the bangs.

arg: freq | 1 | frequency, Hz; also the right inlet
attr: amp | 1 | the height of the wave
tip: For real work take `gen.sin`: it has a clock of its own.
see: gen.sin, lab.ema, py

# lab.stats
> Mean and deviation of the last values; an example of a node with memory in Python.
It keeps the last N numbers and gives the mean on the left and the standard deviation on the right.

arg: N | 50 | how many values to look at
tip: For real work take `mean` and `std`.
see: mean, std, lab.ema, py
