# @widget
note: Every widget also takes `@label` (a title), `@size`, `@color`, and can be put on the panel: [The editor](../09-editor.md).

# @value
attr: min | 0 | the lower end
attr: max | 1 | the upper end
attr: int | off | whole numbers only
attr: persist | off | keep the value when the patch is closed
msg: a number | set the value and send it
msg: bang | send the value again
msg: a number on the right inlet | set the value, send nothing

# button
> A button that sends a bang.
Click it, or send it anything: it flashes and passes a bang on. So it is also a small lamp that shows *when* something happens.

use: widget
tip: Before you connect anything, press it and look at what the next box does.
see: toggle, message, bang

# toggle
> An on/off switch.
A click turns it over. It sends true and false, which start and stop a `metro`, open a `valve` or switch a pin.

arg: on | off | the state at the start
attr: persist | off | keep the state when the patch is closed
msg: bang | turn over
msg: a number | 0 switches off, everything else on
use: widget
see: button, valve, led, metro

# valve
> A switch on the wire: open, messages pass; closed, they stop.
The left inlet takes the messages. A click opens and closes it, and so does a message on the right inlet.

arg: open | 0 | 1 begins open
msg: a number on the right inlet | 0 closes, everything else opens
msg: bang on the right inlet | turn over
use: widget
tip: The record button of a logger: the readings go through a `valve` to `csv.write`.
see: gate, toggle, change

# slider
> A slider to set a value by hand.
Drag it, and the number goes out as you move.

arg: initial | min | the value at the start
use: value
attr: orient | by its shape | `vertical` or `horizontal`
use: widget
tip: While you drag, many values go out. In front of a slow instrument put a `change`, or send only on a button.
tip: For an exact value a `number` is better.
see: knob, number, gen.sin, clip

# knob
> A round knob to set a value by hand.
Does the same as a slider in less room.

arg: initial | min | the value at the start
use: value
use: widget
see: slider, number, midiin

# number
> Shows a number and lets you type or drag another.
The most exact way to set a value. Between two boxes it shows what passes through.

arg: initial | 0 | the value at the start
attr: min | | the lowest value it takes
attr: max | | the highest value it takes
attr: int | off | whole numbers only
attr: decimals | | digits after the point, on the screen only
attr: unit | | the unit behind the number
attr: persist | off | keep the value when the patch is closed
msg: a number | set the value and send it
msg: bang | send the value again
msg: a number on the right inlet | set the value, send nothing
use: widget
see: slider, display, float

# menu
> A list to choose from.
Gives the number of the choice, from 0, on the left and its name on the right.

arg: item… | | the choices
attr: persist | off | keep the choice when the patch is closed
msg: a number | choose by the number
msg: a word | choose by the name
msg: bang | send the choice again
use: widget
tip: Make the items the commands themselves, and the right outlet goes straight to the instrument.
see: radio, select, message

# radio
> A few choices, all visible.
Works like `menu`, but every choice has its button. Best for two to five.

arg: item… | | the choices
attr: persist | off | keep the choice when the patch is closed
msg: a number | choose by the number
msg: a word | choose by the name
msg: bang | send the choice again
use: widget
see: menu, toggle

# message
> A message ready to send.
Click it, or send it a bang, and what is written in it goes out. For commands (`*IDN?`), for fixed values, for a list such as `10 500` for a `line`.

arg: value… | | one word or number, or several: then it is a list
tip: The edge with the notch tells it from a common box.
tip: It sends its own text whatever comes in. To put a value into a message, use `pack`.
see: button, trigger, pack, loadbang

# textedit
> A field to type text into.
The text goes out when you press Enter. For the name of a sample, a file name, an address.

attr: persist | off | keep the text when the patch is closed
msg: a text | put it into the field, send nothing
msg: bang | send the text
use: widget
see: message, join, csv.write

# display
> Shows the last value, whatever it is.
A number, a word, a list: the fastest look into a wire that stays on the screen.

attr: unit | | the unit behind the number
attr: decimals | 3 | digits after the point
use: widget
see: number, print, gauge, textlog

# led
> A lamp.
On for true and for any number but 0.

use: widget
tip: `@color red` for alarms, `@color green` for "all is well".
see: toggle, >, button

# gauge
> A dial with a needle.
Reads well from across the room.

attr: min | 0 | the left end of the scale
attr: max | 1 | the right end of the scale
attr: unit | | the unit under the needle
attr: decimals | | digits after the point
use: widget
see: bar, display, chart

# bar
> A bar that fills: a level, a tank, a progress.
attr: min | 0 | empty
attr: max | 1 | full
attr: orient | by its shape | `vertical` or `horizontal`
use: widget
see: gauge, slider

# chart
> Draws values over time, like a paper recorder.
Connect a number, and the line begins to run. For several lines give their number: `chart 2` has two inlets.

arg: series | 1 | how many lines, up to 8
attr: span | 10 | seconds that are visible
attr: min | by the data | the lower end of the scale
attr: max | by the data | the upper end of the scale
attr: keep | span | `span` keeps what is visible, `all` keeps everything from the start
msg: clear | empty the chart
msg: dump | send the points out: the times and the values, as two arrays
msg: dump values, dump times | only one of the two
use: widget
tip: The chart is for looking. To keep data for sure, write them with `csv.write` as well.
tip: Whole blocks of samples belong in a `plot` or a `scope`.
see: plot, scope, xy, csv.write

# plot
> Draws a whole array at once.
Every message replaces the picture. A waveform brings its time axis with it, a spectrum its hertz.

attr: min | by the data | the lower end of the scale
attr: max | by the data | the upper end of the scale
use: widget
see: chart, scope, array.fft, waveform

# scope
> An oscilloscope: a picture that stands still.
With a trigger level the picture always begins where the signal rises through the level.

arg: channels | 1 | how many traces
attr: samples | 512 | samples across the screen
attr: trigger | off | the level at which the picture begins, on a rising edge
attr: min | by the data | the lower end
attr: max | by the data | the upper end
msg: numbers | added at the end
msg: an array | replaces the trace
msg: clear | empty the screen
use: widget
see: plot, chart, gen.sin, collect

# xy
> Draws one value against another.
Send pairs `x y`: current against voltage, a path in a picture, a hysteresis loop.

attr: points | 1000 | how long the trail is
msg: x y | the next point
msg: clear | empty the picture
use: widget
tip: The pair is made by `pack`. Its left inlet fires, so the other value should come first.
see: chart, pack, plot

# histogram
> Shows how often each value comes.
Is the noise a bell, are there two states, does the converter miss steps? A histogram shows at a glance what a mean hides.

attr: bins | 20 | number of bars
attr: min | by the data | the left end
attr: max | by the data | the right end
attr: window | 10000 | how many of the last values count
msg: a number | one more value
msg: an array | show this one instead
msg: clear | empty it
use: widget
see: std, cv.histogram, random

# table
> Shows a list as rows.
A list in a list gives columns. For peaks, found objects, lists of devices.

use: widget
see: textlog, display, csv.read

# textlog
> The last messages as lines of text.
A log on the panel: answers of an instrument, events with their names.

attr: lines | 100 | how many lines to keep
msg: clear | empty it
use: widget
see: print, table, display

# logic
> Shows a capture of a logic analyzer.
A row for each channel, and under them what the decoder has read. Zoom with the wheel.

msg: clear | empty it
use: widget
see: sigrok.capture, sigrok.scan

# video
> Shows pictures from a camera, or of any step on the way.
Put one after each stage while you build, and you see what each filter does. Drag a rectangle on the picture, and its place comes out: the region for `cv.crop` or `cv.stats`.

attr: width | 640 | wider pictures are made smaller for the screen; the data in the patch stay as they are
attr: quality | 70 | JPEG quality, 1 to 100
use: widget
tip: Over a slow network make `@width` and `@quality` smaller.
tip: The rectangle is dragged in the locked patch or on the panel.
see: camera, cv.crop, cv.stats, image.save

# note
> Text on the patch: a title, a hint, a warning.
Markdown makes headings, **bold** and lists. It has no inlets, and it lies behind the other boxes, so a large one can be a frame around a group.

arg: text | | the words
attr: text | | the same, longer: written in the inspector
attr: tone | text | `text`, `weak` or `dim`: how loud it speaks
attr: size | by the text | width and height
tip: Write *why*, not what. The boxes say what they do, but not why the limit is 62.
see: p, print, textlog
