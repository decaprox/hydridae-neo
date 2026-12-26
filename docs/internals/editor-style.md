# Editor style: the drawing language

How `hy-editor` looks: themes, line thicknesses, windows, trays, dimension lines, notes. Behaviour, canvas geometry and gestures are in [06-editor](06-editor.md); where they differ, the code and chapter 06 are right.
Comments in the code refer to this file as `editor-style §4.x`: do not change the section numbers.
The code: `editor_core/look` (colours and thicknesses), `editor_widgets/drawing` (primitives), `editor_widgets/style.cpp` (the style sheet).

The pictures are in `editor-style/` (a mock-up, not a pixel contract): `V1-drawing-language.png` — all primitives, `T1-tokens.png` — the tokens of both themes; `D1`…`D8` — the button and the switch, the menu header, the palette, search, the inspector, alignment, the Widgets window, editing a note; `N1` — a patch, `N2` — the panel, `N3` — the states of a note, `N6` — the connection LED.

## 2. Principles (when in doubt, follow them)

1. **The canvas comes first.** Every element of the shell covers as little of the canvas as possible and is removed by one action.
2. **Nothing superfluous.** No counters, key hints in the palette, status bar, duplicate buttons or numbering.
3. **Colour = data.** Everything that is not data is neutral grey. The role of a line is given by its **thickness**, not by an outline or a colour. States rest on shape (the LED, the error mark, dimension lines).
4. **A drawing.** Square corners; no shadows, gradients, dashes, or frames around windows and the sheet. A window is a table, a selected object is dimensions.
5. **Contracts stay:** the geometry of `06 §4`, the gestures of `§6`, the patch format and the protocol do not change.

## 4. Requirements

### 4.1. The shell of the main window

- The central widget is a stack: the connection screen · `PatchView` · `PanelView`. Everything else is **child widgets on top of it**, not `QDockWidget` and not `Qt::Tool`: on Wayland an application does not control the position of such windows. The windows do not leave the main window.
- There is no `QMenuBar`, `QStatusBar`, `QToolBar` or Console dock. The role is in the LED and the menu header; the document is in the window title; the subpatch breadcrumbs (`06 §14`) are a small caption right of the menu button while a subpatch is open.
- The menu commands are built from `editor_core::menu_items` (enabled/checked at every showing and after polling the session).

### 4.2. The menu button and the connection status (`D1`, `D2`, `N6`)

- A 30×30 button at (8, 8) is a **tray** (§4.12.2): a "three bars" icon of 16 px, in the bottom right corner a 9×9 LED (inset 3 px). Pressing it opens the menu; when active the fill is hover.
- The menu is a table window (§4.12.2): a header (the LED + the address `host:port`, monospaced; a line with the role + the action buttons) with a hairline under it, below File · Edit · View · Help with an arrow; a submenu opens on the right, a table window too. The row of an open submenu has the hover background and a 2 px strip of the selection colour on the left. The contents of File/Edit/View/Help are in `06 §12`; key hints stay in the menu (only the Palette has none).
- The LED is coded by **shape**, not colour: a filled square — connected, the role is editor; an outline — connected, read-only; half-filled — reconnecting; crossed — no connection. Its colour is the theme's text colour.
- The actions in the menu header: read-only → "Take lock"; reconnecting → "Cancel"; no connection → "Retry".
- Three shapes are drawn now; the half-filled square for reconnecting is not done ([TODO](../TODO.md)).

### 4.3. The switch Patch | Panel (`D1`)

- At the top centre, y = 8: a tray with two **tabs** "Patch | Panel" (height 22, width 60), the lock button and the presets button (`06 §2`). The active tab has bold text in the colour text and a 2 px line of the colour selection under it; an inactive one has weak text and no line. Tabs have no background.
- The lock button is `Ctrl+E`: run/lock in the patch, arrange/lock on the panel. Without the editor role it is disabled.
- Switching changes the central widget and the set of floating windows (§4.8); the position and state of every window are remembered separately.

### 4.4. Floating windows (`D3`, `D5`, `D7`)

- A 24 px title: a handle (6 dots) to drag by, the name 12 px bold, on the right a caption (monospaced, dim), 20×20 buttons: pin ("keep above the other floating windows") and close; collapsing to the title is a double click on it. The bottom right corner is a resize handle.
- The look is a table window (§4.12.2): the window background, a bold line on top and bottom, a hairline under the title, **no** side lines, **no shadow** in both themes. Square corners.
- A click on a window raises it. Events outside the windows go to the canvas.
- Position, size, visibility, collapsed and pinned state are saved in `editor.json`. View → "Reset layout" restores the default; View → Palette / Inspector / Widgets / Log show closed windows.

### 4.5. Palette (`D3`, `D4`)

- On the left by default: x = 8, y = 42, width 198. The search field is 24 px ("search objects") with an **underline**, the groups are below it.
- **All groups are collapsed except `ui`.** A collapsed group is a 22 px row: a chevron, the name, the number (on the right, dim). The expanded `ui` is a grid of 4 columns, 44 px cells, 24 px icons, the cell under the cursor in the hover colour.
- **There are no key hints in the palette.**
- Search (the ranking is `06 §8`): the window widens to 240 px, below is a list of results: the name (monospaced, bold) and the category on the right, the description 11 px grey in 2–3 lines; the chosen row has the hover background and a 2 px selection strip on the left; while searching the field's underline has the selection colour; Enter inserts the best result.

### 4.6. Inspector (`D5`)

- On the right: x = window − 288, y = 42, width 280, margins 10, font 12, fields 24 px (an **underline**, §4.12.3), port rows 24 px. Section captions are in capitals, 10 px grey, with a hairline under them: TEXT, @LABEL, PANEL (On panel + x/y/w/h in pairs + "Show node in patch"), INLETS (name, type, value field, `send`), OUTLETS (name, type, the live value **in the type's colour**).
- It shows one node; for a multiple selection — "N nodes" and a list; without a selection it is collapsed with the caption "no node selected". There are no node numbers in the title and the list, only the name and the text (in the log `#id` stays: it is a link to the node, §4.7).
- `note` has its own sections (§4.9): Text, `@tone`, Panel; no ports.

### 4.7. The log is a watermark

- The bottom right corner (right 12, bottom 10), the last ≈ 10 lines, aligned right: time (dim) · the node's `#id` (dim) · text (weak), 11 px monospaced, line height 15, the overall opacity 0.66, a 3 px halo of the background colour around the text (readable over the grid), **no gradient**.
- An error line has the colour "error" (bright white on dark, black on light) without a change of font; there is no mark in the log.
- The mouse passes through (`WA_TransparentForMouseEvents`): the log takes no gestures of the canvas.
- View → "Log" shows/hides the watermark. The full history (`clear`, scrolling) is **a floating window hidden by default**, "Log window" (View → Log window).

### 4.8. The panel as a mode of the main window (`N2`, `D7`)

- "Panel" in the switch shows `PanelView` in the same window. The panel's floating windows are **Widgets** (instead of Palette, x = 8, y = 42, width 220) and Inspector.
- Widgets: a list of the patch's widgets (the kind's icon, name, `@label`; the checkbox **On panel**), notes have the same rows; the chosen row has the hover background and a 2 px selection strip on the left; at the bottom "Go to patch" and "+ Note" (buttons with a 1 px hairline frame, §4.12.3). Widgets get onto the panel **only from the patch**: by the checkbox On panel (here or in Inspector).
- The sheet fills the whole window at 1:1 (`06 §11`). In Arrange: a grid of dots with a step of 10 px (X-21); **unselected objects are not marked at all**; the right button gives only "Remove from panel". Coordinates and sizes are in logical px.
- Present is `F11` from panel mode: full screen without the menu button, switch, windows and log; `Esc` leaves it; `--present` starts so at once.
- **The separate panel window stays** (View → "Detach panel", `F2`) for a second monitor: the same `PanelView` in a top-level window. While the panel is detached the segment "Panel" of the main window opens/raises its window.

### 4.9. Notes on the panel (`N3`, `D8`)

- **A note on the panel is an existing `note` node** (Markdown, no ports, X-18), not a new kind of object: the patch format and the protocol do not change.
- **The note's font is monospaced**, the same as that of node text (a character is ≈ 0.6 of the size wide). The four steps S M L XL differ by size.
- Creation: a double click on an empty place of the panel in Arrange, or the button "+ Note" in the Widgets window → a `note` node is created in the patch (a free place), put on the panel at the clicked point (snapped to the grid) and **the WYSIWYG in-place editor** opens at once (`note_editor`). This is the only case where a node appears from the panel.
- Editing is as on the canvas (`06 §7`): `# `/`## `/`### `, lists, `Ctrl+B`/`Ctrl+I`, `Enter`, `Shift+Enter`, `Esc` or a click outside — done. The height grows with the text; after editing — `SetPanel` with the measured height.
- The format bar 236×28 is a **tray** (§4.12.2) above the note (below it if there is no room above or it is taken; then the width's dimension line goes below the bar): the size **S M L XL** = paragraph · `###` · `##` · `#` for the current paragraph; three tone dots = the attribute **`@tone`** `text | weak | dim` (`text` by default; the colours come from the theme); the bin deletes the node (with undo).
- Selection is **dimensions** (§4.12.4): the width under the note, the height on the right, 26 px away; side handles (a 7×7 square, the canvas background, an outline of 1.5 px in the selection colour) in the middle of the sides change the width. There is no frame or chip. The bounds of the object are seen only by the dimension lines, the text is inset by 4 px from the left bound. Guides and distances are as for widgets (§4.10).
- It is drawn under the panel's other objects (like `is_underlay` on the canvas). In Present it is only text and does not react to clicks. In the patch a note with On panel has the same "on the panel" icon as other widgets.
- The inspector of a note: Text, `@tone`, Panel (On panel, x/y/w/h) — `N2`.

### 4.10. Alignment, guides, dimensions (`D6`, `N5`)

- **The alignment bar** 200×28 is a tray: ⟨align left · center · right⟩ | ⟨top · middle · bottom⟩ | ⟨distribute H · V⟩. It appears above a selection of two or more objects (nodes in the patch; widgets and notes on the panel), below it if there is no room above. Distribution needs three objects, otherwise its buttons are disabled. One action is one undo step.
- **Guides:** **solid** 1 px lines of the colour guide through aligned edges and centres of neighbouring objects; while dragging there is snapping (a threshold of 4 px on the screen) to guides and to equal gaps.
- **Distances:** a dimension line (§4.12.4) of the colour guide between the selection and the nearest neighbours; in patch units (on the panel — logical px). Shown while dragging and for a selected group.
- **The size of the selection:** dimension lines of the colour selection (§4.12.4); for one object — its width and height, for a group — the width and height of **the whole group** (its objects have none of their own). There is no size chip.
- The switch "Snap to guides" is in View.

### 4.11. Themes and colour (`T1`)

Dark is almost black and neutral; light is light grey with white windows. All colours are neutral greys (R = G = B) except those of data. The table is `Look::dark()/light()` (`look.cpp`); the other data classes and series 3–8 are there too and in `06 §13` (there is no turquoise or cyan).

| Role | Dark | Light |
|---|---|---|
| canvas | `#0B0B0B` | `#F2F2F2` |
| windows, menus, trays | `#141414` | `#FFFFFF` |
| hover / active background | `#222222` | `#E6E6E6` |
| thin lines, coarse grid, hairlines | `#2E2E2E` | `#D2D2D2` |
| fine canvas grid | `#171717` | `#E8E8E8` |
| the grid inside widgets | `#262626` | `#E0E0E0` |
| **rule** — bold lines of windows and trays, underlines of fields | `#7A7A7A` | `#858585` |
| scroll bar handle | `#444444` | `#BDBDBD` |
| text | `#F3F3F3` | `#161616` |
| weak text | `#A6A6A6` | `#555555` |
| dim text (section captions) | `#8B8B8B` | `#626262` |
| node outline | `#D9D9D9` | `#2B2B2B` |
| selection (dimensions, tab, row strip, handles) | `#FFFFFF` | `#000000` |
| guides, distances | `#C8C8C8` | `#4A4A4A` |
| error (text) | `#FFFFFF` | `#000000` |
| **number** (wires, ports, values, series 1) | `#6AA15F` | `#37742F` |
| **bang** | `#C9A93A` | `#876900` |
| **any** | `#8F8F8F` | `#6B6B6B` |
| **chart series 2** | `#C88A46` | `#A9570F` |

- Wires and series are **solid** (no dashes). Types differ only by colour.
- The contrast is at least 4.5:1 for text and data colours on the canvas and on the window colour; `rule` lines — at least 3:1 to the canvas (dark 4.6, light 3.3).

### 4.12. The drawing language (`V1`, `T1`)

Drawing rules shared by the whole editor. The reference is `V1-drawing-language.png`.

**4.12.1. Three thicknesses.** The role of a line is given by its thickness; its colour follows the role (text, rule, hairline, data).

| Thickness | px | Where |
|---|---|---|
| thin | 1.0 | grid, dimension and extension lines, guides, hairlines, underlines of fields, frames of small buttons |
| normal | 1.4 | wires, chart series, ports, icons, hops at crossings |
| heavy | 2.2 | outlines of nodes and widgets, chart axes, bold lines of windows and trays (the colour `rule`), the active tab (2 px) |

Thicknesses are in **screen px and do not depend on the zoom**.

**4.12.2. A window and a tray.**

- *A table window* (Palette, Inspector, Widgets, menus and submenus): the window background; on top and bottom a heavy line of the colour `rule`; under the title (and the menu header) a thin line of the hairline colour; no side lines; no title fill; no shadow. The contents are a table: sections, rows, underlined fields.
- *A tray* (the menu button, the switch, the alignment bar, the format bar): the window background; on top a heavy line of the colour `rule`; at the bottom a thin line of the colour `rule`; no side lines. An active tray has the hover background.

**4.12.3. Fields, buttons, rows.**

- *An input field* (`TEXT`, `@LABEL`, a port's value, search): height 24 px, only a thin bottom line of the colour `rule`, no background; in focus the line has the selection colour; the text is monospaced if it is a value or an object's name.
- *A button with text* (`send`, "Take lock", "Go to patch", "+ Note"): a 1 px rectangle of the hairline colour, no fill; under the cursor — the hover background. Icon buttons (pin, close, alignment) have no frame, a weak icon, under the cursor — the hover background.
- *A checkbox* 14×14: a 1 px weak frame, the canvas background; on — a tick of the selection colour and a selection frame.
- *The chosen row of a list* (a search result, a Widgets row, a menu row): the hover background and a 2 px selection strip at the left edge.
- *A tab*: see §4.3.

**4.12.4. Dimension lines** (selection, distances). One primitive, two colours: selection — the dimensions of a selected object, guide — the distances to neighbours.

- A thin line; at its ends **filled arrows** (a triangle 6 px long, 4.4 px wide, its tip on the extension line) and short ticks across the line (8 px).
- The number is 11 px, **above** a horizontal line (5 px higher) or left of a vertical one (rotated by −90°); the digits have a 3 px halo of the background colour so that the line under them and neighbouring text do not interfere.
- Selection: the width is under the object, 16 px away (50 px if a note's format bar is there); the height is on the right, 16 px away (26 px for a note, so as not to touch the side handle). If the object is at the window's edge the lines go to the opposite side.
- The numbers are in logical units: for a node or widget of the patch — patch units (not screen px), on the panel — logical px.
- **Selection changes nothing in the object itself**: a node's outline stays heavy in the node outline colour, no fill or frame is added. For several objects — the dimensions of the group (§4.10).
- Dimension lines are drawn over neighbouring objects.

**4.12.5. Crossing wires.** A horizontal segment of a wire that crosses a vertical segment of another wire inside it (not at a junction) goes round it by a semicircle of radius 6 px bulging upwards; the vertical wire is not interrupted. The wires' colours do not change. Junctions (dots) are drawn as usual.

**4.12.6. The panel's sheet.** The sheet has the canvas colour and fills the window; it has no frame. In Arrange it has a grid of dots with a step of 10 logical px (a square of 1.4 px, the hairline colour); in Present there is no grid.

**4.12.7. The canvas grid.** The patch's graph paper: a fine and a coarse grid of lines, the colours are in the table of §4.11.

**4.12.8. What there is not**: dashes; shadows and gradients; frames around windows, trays, the sheet; corners and an outline of the selection; a size chip; hatching inside objects; node numbers on the canvas and in Inspector; marks on unselected objects in Arrange.
