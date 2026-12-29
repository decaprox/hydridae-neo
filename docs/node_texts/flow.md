# trigger
> Sends one message to several places in an order you can see: from right to left.
When two wires leave the same outlet, nothing in the picture says which one is first. `trigger` makes it plain. Each argument is an outlet and says what comes out of it; the rightmost fires first.

The usual job: put a value on a cold inlet *before* the hot one fires. `t b f` first sends the number from the right outlet, then the bang from the left one. More in [How a patch thinks](../02-how-a-patch-thinks.md).

arg: b f i s l a … | b b | one outlet for each: `b` a bang, `f` a number, `i` a whole number, `s` a word, `l` a list, `a` the message as it came. Anything else is a constant that is sent as it is
tip: `t b b b` is a sequence of three steps.
tip: A constant saves a message box: `t b 0` sends 0, then a bang.
see: loadbang, message, pack, bang, uzi

# route
> Sends a message where its first word says.
`temp 21.5` goes to the outlet named `temp`, and only `21.5` comes out. What fits no name leaves unchanged through the last outlet. It is the natural partner of devices that send `name value`.

arg: key… | | one outlet for each word or number; a last outlet for the rest
msg: a list | looks at the first item, sends the others on
msg: a single value | if it fits a key, a bang comes out there
tip: To compare the whole message and only learn *that* it came, use `select`.
tip: Is the message a dict and not a list? Then `get` is what you want.
see: select, case, get, unpack, serial

# select
> A bang when a certain value comes.
Each argument has an outlet, and the outlet bangs when the input equals it. Everything else goes to the last outlet unchanged. Good for commands (`start`, `stop`) and for states.

arg: value… | | what to wait for
tip: Numbers are compared by value: 1 and 1.0 are the same.
tip: Ranges and "greater than" are in `case`.
see: case, route, ==, change

# case
> Sorts values by conditions: cold, fine, hot.
The value goes to the outlet of the first pattern it fits. If none fits, it leaves through the last one.

arg: pattern… | | a value; `<5` `<=5` `>5` `>=5`; `!=x`; `1..5` for a range with both ends; `*` for anything
attr: all | off | send to every pattern that fits, not only the first
tip: The order counts: `case <10 <20 <30` sorts into steps, because the first fit wins.
tip: For an alarm that must not flicker around the limit, use two limits: `case <58 >62` switches off below 58 and on above 62.
see: select, route, >, gate

# change
> Lets a value through only when it is a new one.
A sensor says `21` a hundred times; `change` says it once. Use it before a file, a network message or anything that should happen once for each change.

arg: initial | | the value to compare the first one with; without it the first value always passes
tip: Noise in the last digit is a change too. Round first: `expr round(x * 10) / 10`, then `change`.
see: select, deriv, valve

# counter
> Counts bangs.
Each bang sends the number and makes it one larger. With a maximum it starts again, and the right outlet tells when. So it is a step number, a file number or a divider: `counter 1 10` bangs on the right for every tenth bang.

arg: min | 0 | the first number
arg: max | no end | the last number, then `min` again
msg: bang | send the number, count on
msg: reset | back to `min`
msg: a number on the right inlet | the number for the next bang
tip: The number that comes out is the one *before* the count: the first bang after `reset` gives `min`.
see: metro, uzi, for, int

# for
> Counts through a range in one go: 0, 5, 10.
One bang sends all the numbers, then `done`. They come one right after the other without any time between them, so it is the tool for filling and computing, not for a sweep that has to wait for an instrument.

arg: start | 0 | the first number
arg: end | 9 | the last number, it is included
arg: step | 1 | the distance; a negative one counts down
tip: For a sweep with pauses let a `metro` drive a `counter`: [Tutorial: sweep a voltage](../04-sweep.md).
tip: Whole numbers stay whole. `for 0 1 0.25` gives numbers with a point.
see: uzi, counter, list.range, iter, while

# uzi
> Many bangs at once.
A bang in, N bangs out, right away. The right outlet gives the number of each, from 1, before its bang. At the end comes a bang on `done`.

arg: count | 1 | how many bangs
msg: bang | run
msg: a number | set the count and run
tip: Ten random numbers: `uzi 10` into `random`.
see: for, counter, trigger, random

# while
> Repeats a part of the patch until a condition is met.
A bang on the left starts it. The left outlet bangs the body of the loop. The body computes and sends an answer to the right inlet: true means once more, false means done.

arg: max-iterations | 10000 | after so many rounds the loop stops with an error: a safety rope
tip: The loop runs in one moment. Nothing else happens in the patch until it is finished, so do not wait for an instrument in it.
tip: Most loops are simpler as a `for`, or as three lines of `py`.
see: for, uzi, value, py

# gate
> Sends messages to the outlet you choose, or nowhere.
The left inlet says which outlet is open, the right one takes the messages. 0 closes all.

arg: outlets | 1 | how many outlets
arg: initial | 0 | which one is open at the start; 0 is none
msg: a number on the left inlet | open this outlet
tip: Note the order of the inlets: the messages go to the **right** one.
tip: For a plain open and closed with a switch on the panel, take `valve`.
see: valve, select, case, route

# iter
> Takes a list apart: one item after another.
Each item comes out of the left outlet, its number from 0 out of the middle one just before. A bang on `done` follows the last. Everything after `iter` works on one value at a time.

tip: The items come at once, in one moment. To send them with pauses, use `metro`, `counter` and `list.get`.
tip: To compute with all numbers of a list or an array you do not need a loop: `expr` takes whole arrays.
see: for, list.get, unpack, csv.read

# pack
> Puts several values into one list.
A value on the left inlet sends the list, the other inlets only store. That is how a row for a file is made: time, volts, amps.

arg: initial… | 0 0 | one inlet for each argument; the value it holds until something comes
msg: bang on the left inlet | send the list again
tip: The words stay in place: `pack VOLT 0` with a number on the right inlet makes the command `VOLT 5`.
tip: The left one fires. Let the values on the right come first, with a `trigger`.
see: unpack, trigger, csv.write, dict.from

# unpack
> Takes a list apart: every item has its outlet.
The opposite of `pack`. The outlets fire from right to left.

arg: placeholder… | 0 0 | one outlet for each argument; the values themselves do not matter
tip: Items without an outlet are dropped. For a list of unknown length use `iter` or `list.get`.
see: pack, iter, list.get, route

# pack.bin
> Makes bytes from numbers, for devices with a binary protocol.
The format says how each number is written, as in Python's `struct`: `>BHf` is one byte, two bytes and a 4-byte float, high byte first.

arg: format | | first the order of bytes: `<` low byte first, `>` high byte first. Then a letter for each number: `b B` 8 bits, `h H` 16, `i I` 32, `q Q` 64 (small letters with a sign), `f` float, `d` double, `?` yes or no, `x` an empty byte. A number before a letter repeats it: `4H`
tip: The manual says "big endian" or "Motorola"? That is `>`. "Little endian" or "Intel" is `<`.
see: unpack.bin, serial, pack

# unpack.bin
> Reads numbers out of bytes, for devices with a binary protocol.
The format is the same as for `pack.bin`. The input is bytes, for example a frame of `serial @framing cobs`, or a list of byte values. A list of numbers comes out.

arg: format | | see `pack.bin`: `<HHf` is two 16-bit numbers and a float, low byte first
tip: Nonsense numbers mean most often the wrong byte order. Try `>` for `<`.
see: pack.bin, serial, unpack

# join
> Glues a list together into one text.
`192 168 1 10` with the separator `.` becomes `192.168.1.10`. For file names, addresses and commands.

arg: separator | a space | what to put between the items
tip: A file name with a number: `pack run 0`, then `join _` gives `run_7`.
see: pack, list.append, csv.write, image.save

# get
> Takes one thing out of a dict or a list.
From a dict by its key, from a list by its place, counted from 0. What is not there goes to the right outlet as it came, so you can see it or do something else.

arg: key or index | | what to take; −1 is the last item of a list
tip: JSON from a web service or MQTT comes as a dict. `get temp` is all it needs.
tip: Deeper things: two `get` in a row, or `dict.get` with a list of keys.
see: dict.get, list.get, route, http.request

# send
> A wire without a wire.
What goes in comes out of every `receive` with the same name, anywhere: in another corner, in a subpatch, on another page.

arg: name | | any word; without it, the right inlet gives the name
tip: Use it for what is needed everywhere, such as `stop`. Many hidden wires make a patch hard to follow.
tip: To keep a value and ask for it later, use `value`.
see: receive, value, p

# receive
> The other end of `send`.
Gives out what any `send` with the same name takes in.

arg: name | | the word to listen to
msg: a word on the inlet | listen to this name from now on
tip: When several `receive` have one name, their order is not a promise. When the order counts, use one and a `trigger`.
see: send, value

# value
> A variable that the whole patch shares.
All `value gain` boxes are the same number. Put one next to a slider to write it, others where it is needed.

arg: name | | the name of the variable
msg: bang | send the value; 0 if nobody has set it
msg: anything else | store it, send nothing
tip: It does not tell anyone that it has changed. To pass news on at once use `send`.
tip: It is empty again when the patch is loaded.
see: send, float, while
