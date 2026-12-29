# The editor and the panel

![The editor window: palette, patch, inspector](images/editor.png)

`?` shows the list of keys. `Alt+X` finds a command by its name.

## Make and connect

| To | Do |
|---|---|
| make a node | `N`, or a double click on an empty place, and type; or drag it from the palette |
| find a node | `Ctrl+F`, and words from its name or description |
| make a widget at once | `B` button, `T` toggle, `I` integer, `F` number, `S` slider, `D` dial, `L` LED, `M` message, `C` note |
| connect | drag from an outlet to an inlet |
| take a node under the selected one | select it, then make the next: they get connected |
| change a node | double click, or `Enter` when it is selected |
| read about a node | `F1`: an example, from which you can copy |
| delete, undo, redo | `Del`, `Ctrl+Z`, `Ctrl+Shift+Z` |
| duplicate | `Ctrl+D` |

While you type into a box, a list offers names, and after the name it shows the arguments. `Tab` takes the suggestion.

The first argument of a widget is its first value. `@label` is its caption, `@min` and `@max` its range, `@unit` and `@decimals` how its number looks.

## Move around

| To | Do |
|---|---|
| move the sheet | the wheel, or drag with the middle or right button |
| zoom | `Ctrl` + wheel |
| select several | drag a frame, or `Shift` + click |
| align | select two or more: a bar with buttons appears above them |
| open a subpatch, or the code of `py` | middle click |
| leave a subpatch | `Ctrl+Up`, or a click outside its frame |

## Edit and lock

In an unlocked patch the mouse moves things. In a locked one it operates them. `Ctrl+E` switches. The patch runs in both.

In a locked patch:

- a knob, a slider and a number turn when dragged, and a number takes `Shift` for fine steps and a double click to type;
- on a chart the wheel zooms, a dragged frame shows that part, the middle button follows the data again, and a double click makes it large;
- a right click on a chart saves its data.

## The inspector

It shows the selected node: its text, arguments, attributes, code and ports. **send** next to an inlet puts a value in by hand, the quickest way to try a node. Next to an outlet is its last value. A field applies with `Enter`; leaving it otherwise brings the old value back.

## The panel

`Ctrl+Tab` switches between the patch and the panel. Tick **On panel** in the Widgets window or the inspector.

`Ctrl+E` on the panel means "arrange". A double click on an empty place then makes a note, for headings and instructions. `F2` moves the panel into its own window, for a second monitor. `F11` shows it alone.

For a screen that only shows the panel:

```bash
hy-editor 192.168.1.10:7477 --present
```

## Presets

A preset is the values of all controls of the patch. The button with three sliders opens the list; `Ctrl+Shift+1…9` stores, `Ctrl+1…9` recalls. Presets are saved in the patch.

**Recalling a preset sends its values**: outputs switch and motors move.

## Several people

One client edits at a time, the others watch. The menu shows who you are; **Take lock** there makes you the editor. With `hyd serve --viewers-control` those who watch can use the panel too.

If the connection breaks, the editor waits and reconnects by itself. The patch runs on.

## Look into another patch

`Ctrl+Shift+O` opens a second patch to read and copy from, without running it.
