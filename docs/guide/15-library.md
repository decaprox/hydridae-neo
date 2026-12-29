# Tutorial: a box of your own

Three thermistors need the same two formulas. Instead of copying them three times, you will make a node `bench/ntc` out of boxes, and keep it in a library for all your patches. No Python is needed.

The finished library is in the repository. Start the engine with it:

```bash
build/release/bin/hyd --lib examples/guide/libs serve
```

and open [03-library.hyp](../../examples/guide/03-library.hyp).

![Three thermistors, each with its own box](images/library.png)

Move a slider: it is the voltage on a thermistor. The numbers after the name are its datasheet: 10 kΩ at 25 °C and the constant B. The third one has another B. At the start the log says:

<!-- trace: examples/guide/03-library.hyp 100 -->
```text
air: 25.0
water: 45.0
heater: 69.8
```

## What is inside

Double-click a `bench/ntc` box.

```hyd
[inlet volts] → [expr "10000 * v / (3.3 - v)"] → [expr "1 / (1 / 298.15 + ln(r / 10000) / 3950) - 273.15"] → [outlet celsius]
```

- `inlet` and `outlet` become the inlets and outlets of the box, from left to right.
- In the file, the second formula has `#1` in the place of 10000 and `#2` in the place of 3950. They stand for the **arguments** of the box: in `bench/ntc 10000 3435`, `#1` is 10000 and `#2` is 3435.

The first formula is for a thermistor between the input and ground, with 10 kΩ to 3.3 V. If yours is wired in another way, this is what to change.

## Make your own

1. Build the chain in a new patch and try it. Put `inlet` and `outlet` at its ends.
2. Write `#1`, `#2` where the numbers differ from one use to the next.
3. Save it in a folder of the library, as `libs/bench/ntc.hyp`. The folder `libs` where the engine starts is searched by itself; others need `--lib`.
4. Put a file `hylib.toml` beside it:

   ```toml
   name = "bench"
   version = "0.1.0"
   description = "The sensors of our bench"
   ```

Now type `bench/ntc 10000 3950` in any patch. The palette has the box too, with the description from its patch.

**Change the file, and every patch that uses it changes** within a second, also one that is running. That is the point of it, and a reason to try a change on the bench first.

## Names inside the box

Two boxes that both contain `send level` talk to each other, and you rarely want that. Write `send #0-level` and `receive #0-level`: `#0` is a number of its own for every box.

## When to use what

- Used once, but it makes the patch hard to read: select the boxes and make a **subpatch** (`p`).
- Used in many places: a box of your own, as here.
- Many of the same at once: [`clone`](08-recipes.md#make-eight-of-the-same).
- It needs a loop or a library of Python: [a node in Python](07-python.md).
