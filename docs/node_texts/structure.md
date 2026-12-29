# p
> A patch inside a box: keeps a big patch readable.
Double-click the box to open what is inside. The `inlet` and `outlet` boxes in there are its inlets and outlets, from left to right. The easiest way to make one is to select some boxes and choose *Encapsulate*.

arg: name | | the title on the box
tip: A `p` belongs to its patch. If you want the same box in many patches, make a library: [A box of your own](../15-library.md).
tip: `send`, `receive` and `value` go through the wall: names are the same inside and outside.
see: inlet, outlet, clone, send

# inlet
> An inlet of a subpatch.
Put it inside a `p` or a library box, and an inlet appears on the box outside. What arrives there comes out here. Move `inlet` boxes left or right to change the order.

arg: name | | shown when the mouse is over the inlet outside
attr: cold | off | mark the inlet as cold: the box outside only takes the value there
tip: Give names. In half a year `setpoint` says more than "the second from the left".
see: outlet, p, clone

# outlet
> An outlet of a subpatch.
What you send to it leaves the box outside. Outlets are numbered from left to right, by the place of the `outlet` boxes.

arg: name | | shown when the mouse is over the outlet outside
tip: When one event sends to several outlets, use a `trigger` and send to the right one first, as all other nodes do.
see: inlet, p, trigger

# clone
> Many copies of one box: a channel once, eight channels at once.
Make a library box for one channel and let `clone` multiply it. The first inlet chooses the copy that the other inlets speak to, 0 speaks to all. What the copies send comes out of the same outlets.

Inside the box `#i` is the number of the copy, from 1, and `#n` is how many there are, so that copy 3 can listen to channel 3.

arg: count | | how many copies
arg: abstraction | | the box to copy, for example `mathx/tally`
arg: args… | | handed to every copy
tip: To know who is speaking, let the copy send its number too: `pack #i 0`.
see: p, inlet, outlet, route
