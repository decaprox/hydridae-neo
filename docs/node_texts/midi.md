# midi.ports
> Lists the MIDI devices of this computer.
Any message asks, two lists answer: inputs on the left, outputs on the right. A part of such a name is what `midiin` and `midiout` want.

see: midiin, midiout

# midiin
> Listens to a MIDI keyboard or a box with knobs.
A cheap MIDI controller is a fine control desk for an experiment: eight real knobs in place of eight sliders on the screen. The messages come as lists of bytes. Send them to `midiparse`, which sorts them.

arg: port-name-part | the first port | a part of the name of the port, for example `nano`
attr: port | | the same as an attribute
msg: a word | change to the port with this word in its name
tip: See what a knob sends: `midiin`, `midiparse`, and a `print` on the second outlet.
see: midiparse, midi.ports, midiout, scale

# midiout
> Sends notes and controls to a MIDI device.
Write what you want as words, the node makes the bytes.

arg: port-name-part | the first port | a part of the name of the port
attr: port | | the same as an attribute
msg: note pitch velocity [channel] | press a key; velocity 0 to 127
msg: off pitch [velocity] [channel] | let the key go
msg: cc number value [channel] | turn a control
msg: pgm number [channel] | choose a program
msg: bend value [channel] | pitch bend, −8192 to 8191
msg: a list of bytes | sent as it is
tip: A note sounds until you send its `off`. A `delay` between the two gives it a length.
see: midiin, midiparse, midi.ports, delay

# midiparse
> Sorts MIDI messages: notes here, knobs there.
Every kind of message has its own outlet. A note comes as `pitch velocity channel`, a knob as `number value channel`, with values from 0 to 127.

tip: One knob out of many: `midiparse`, then `route 7` on the second outlet, then `unpack`.
tip: From 0…127 to volts: `scale 0 127 0 5`.
see: midiin, route, scale, unpack
