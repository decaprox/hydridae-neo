# 2. How a patch thinks

Nothing here is hard, but some of it is not what you would guess. Open the patches in the editor and play with them: they are in [examples/guide](../../examples/guide).

## Values travel along the wires

A node gets a value at an **inlet** on top, does its work, and sends the result from an **outlet** at the bottom. What travels can be:

| Value | Example | Where from |
|---|---|---|
| a bang: "do it now" | `bang` | `metro`, `button` |
| a number | `42`, `3.3` | `slider`, an ADC |
| a word | `start` | `message start` |
| a list | `temp 21.5` | `pack`, a device |
| a dict: values with names | `{volts: 1.5}` | `dict`, JSON |
| an array or a waveform | 500 samples | `collect`, `array.fft` |
| an image | a frame | `camera` |

To see what goes along a wire, connect a `print` to it. Or select the node: the inspector shows the last value of every outlet.

## Hot and cold inlets

**The hot inlet makes a node work. A cold inlet only remembers.** Usually the leftmost inlet is hot and the others are cold.

Look at `+`. A number on the right is stored. A number on the left is added to the stored one, and the sum goes out.

![A trigger sends four messages to a plus node](images/hot-cold.png)

Here 10 goes to the cold inlet, 1 to the hot one, 20 to the cold one, 2 to the hot one:

<!-- trace: examples/guide/02-hot-cold.hyp 100 -->
```text
sum: 11.0
sum: 22.0
```

Four messages, two results. When 20 came, nothing went out. ([02-hot-cold.hyp](../../examples/guide/02-hot-cold.hyp))

In the editor a hot inlet is a filled mark and a cold one an outline.

## Order: the trigger

This is the mistake everyone makes once. To square a number, you connect one outlet to both inlets of `*`:

![The same square twice: two wires from one outlet, and through a trigger](images/order.png)

The numbers 5 and 6 go in:

<!-- trace: examples/guide/02-order.hyp 100 -->
```text
wrong: 0.0
right: 25.0
wrong: 30.0
right: 36.0
```

On the left, 5 came to the hot inlet first, and the node multiplied it by the zero it still had in the cold one. The next time it was 6 × 5. The wires of one outlet work **in the order in which you connected them**. The editor shows that order as small numbers on the wires. (To change it, select a wire and use the buttons in the inspector.)

The order of connecting is easy to get wrong. `trigger` (`t` for short) makes the order a part of the patch. It sends its input out of every outlet, **right to left**: `t f f` first fills the cold right inlet, then fires the hot left one. ([02-order.hyp](../../examples/guide/02-order.hyp))

> **The rule.** When one value goes to two inlets of the same node, or the order matters in any other way, put a `trigger` in between.

The letters say what comes out: `b` a bang, `i` an integer, `f` a number, `s` a word, `l` a list, `a` the value as it is. Anything else is a constant: `t b 0` sends 0, then a bang.

Every node with several outlets sends right to left, so the hot left inlet below it gets its value last.

## Depth first

A node passes its result on, and everything below it finishes, before the next wire starts. So "first the right outlet" means the whole branch under it, to the end. All of it happens at the same moment, however long the chain is.

## Lists are messages

A list with a word in front works like a command: `VOLT 5`, `temp 21.5`. `route` looks at the first word, takes it off and sends the rest to the right place.

![Three messages go into route](images/messages.png)

<!-- trace: examples/guide/02-messages.hyp 100 -->
```text
temperature, C: 21.5
pressure, hPa: 1013
other: humidity 40
```

What `route` does not know leaves whole by the last outlet. ([02-messages.hyp](../../examples/guide/02-messages.hyp))

`pack` makes a list of single values, `unpack` takes it apart, `get` takes one field of a dict. ([02-lists.hyp](../../examples/guide/02-lists.hyp))

<!-- trace: examples/guide/02-lists.hyp 100 -->
```text
third: 5
second: 4
first: 3
amps: 0.2
```

Mind the order again: `unpack` sends its last item first, and only the left inlet of `pack` sends the list.

## Time

`metro` repeats, `delay` waits. All times are in milliseconds. ([02-time.hyp](../../examples/guide/02-time.hyp))

<!-- trace: examples/guide/02-time.hyp 300 -->
```text
start: bang
tick: 0
tick: 1
tick: 2
250 ms later: bang
tick: 3
```

A metronome does not drift: if one tick comes late, the next is still on time.

## Loops

There are two kinds, and they are not the same thing. ([02-loop.hyp](../../examples/guide/02-loop.hyp))

- `for 1 3` sends 1, 2 and 3 **at once**, in the same moment. Good for calculations.
- `metro` with a `counter` makes a step at a time. Good for instruments, which need time between the steps.

A wire from the end of a chain back to its beginning also makes a loop, and it needs a `delay` in it:

![A counter made of a loop with a delay](images/feedback.png)

Without one the turns would never end, so the engine stops them after 100 000 and marks the node with the error `cascade aborted … feedback loop?`. ([02-feedback.hyp](../../examples/guide/02-feedback.hyp))

## Order in a large patch

**A subpatch** is a patch inside a box. Select some nodes and press `Ctrl+G`. A middle click opens the box, a click outside it goes back. Its `inlet` and `outlet` nodes become its ports. ([02-subpatch.hyp](../../examples/guide/02-subpatch.hyp))

**`send` and `receive`** carry a value without a wire: everything sent to a name comes out of every `receive` with the same name. ([02-bus.hyp](../../examples/guide/02-bus.hyp)) Use them for values needed all over the patch. In a small patch wires are better, because you can see them.

**An abstraction** is a patch file used as a node. Save it into a library folder and type its name. See [Recipes](08-recipes.md#use-a-part-of-a-patch-again).

## When something is wrong

A node with a problem shows the message under its box and writes a line to the log. Select it to read the whole message in the inspector. The rest of the patch goes on. The next good input clears the error.

## If you know Max or Pure Data

- Wires of one outlet work in the order of connection, not by their position on the screen as in Max.
- There are no signal (`~`) objects. Fast data goes in blocks: arrays and waveforms.
- A node is not entered again while it is working. In a loop inside one moment the feedback comes after the node has finished.
- `/` always divides as fractions: `7 / 2` is 3.5.
