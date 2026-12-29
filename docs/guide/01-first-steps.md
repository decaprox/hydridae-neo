# 1. The first 15 minutes

You will start the program, build a small patch and turn a knob on a panel. No instruments are needed. Build the program first, as the [README](../../README.md#build) says.

## Start

Hydridae is two programs. The **engine**, `hyd`, runs the patch and talks to the instruments. The **editor**, `hy-editor`, shows the patch and changes it. Start the engine:

```bash
build/release/bin/hyd serve
```

and in another terminal the editor, with the engine's address:

```bash
build/release/bin/hy-editor 127.0.0.1:7477
```

You see an empty sheet. On the left is the palette with all nodes, on the right the inspector, at the top the switch between the patch and the panel.

The engine works on when you close the editor. When it starts again, it opens what you had last; `hyd serve --fresh` starts with an empty sheet.

## The first patch

A patch is boxes with wires between them. Each box is a **node** that does one thing.

1. Point at an empty place and press `N`. Type `metro 500` and press `Enter`. This is a metronome: it ticks every 500 ms.
2. Press `N` again. The new box appears under the selected one and gets wired to it. Type `counter 1 4`.
3. Once more: `N`, `print count`.
4. Click the first box and look at the inspector on the right. Under **Inlets**, press **send** next to `on/off`. The metronome starts.

![Three boxes in a column: metro, counter, print](images/hello.png)

The log in the bottom right corner shows what `print` gets:

<!-- trace: examples/guide/01-hello.hyp 2000 -->
```text
count: 1
count: 2
count: 3
count: 4
count: 1
```

To make the metronome start with the patch, double-click it and change the text to `metro 500 @autostart`. A word after the name is an **argument**, a word with `@` is an **attribute**.

You changed a patch that was running and nothing had to be restarted. The nodes you do not touch keep going, and the counter keeps its count.

The result is in [01-hello.hyp](../../examples/guide/01-hello.hyp).

## Something to look at

Now a signal with controls. Open `examples/guide/01-signal.hyp` with `Ctrl+O`, or build it from the picture:

![A knob and a slider control a sine wave shown on a chart](images/signal.png)

- `gen.sin` makes a sine wave. The knob goes to its right inlet, the frequency.
- `* 1` multiplies the wave by the slider: the amplitude.
- `chart` draws the numbers against time, `display` shows the last one.

You cannot turn the knob yet: a drag moves the box. Press `Ctrl+E` to **lock** the patch. Now the knob turns, and nothing can be moved by accident. `Ctrl+E` again unlocks it.

## The panel

A patch shows how things work. The panel shows only what you need when you use it.

1. Press `Ctrl+Tab`. The **Widgets** window lists the widgets of the patch. A tick in **On panel** puts one on the panel; in this patch they are there already.
2. Press `Ctrl+E` to arrange: drag the widgets, change their size by the corner. `Ctrl+E` again to use them.
3. `F11` shows only the panel, on the full screen. `Esc` returns.

![The panel with the knob, the slider, the chart and the number](images/signal-panel.png)

## Save

`Ctrl+S` saves the patch as a `.hyp` file **on the computer where the engine runs**. That matters when the engine is on another machine.

You can run a saved patch without the editor:

```bash
build/release/bin/hyd run examples/guide/01-hello.hyp
```

## Next

Read [How a patch thinks](02-how-a-patch-thinks.md): ten minutes that will save you hours. If you cannot wait, go to a [tutorial](README.md) and come back at the first surprise.
