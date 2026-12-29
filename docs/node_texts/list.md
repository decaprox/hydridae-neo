# list.append
> Puts an item at the end of a list.
arg: item | | what to add; also the right inlet
tip: To collect numbers one by one, `collect` and `ring` are simpler.
see: list.prepend, list.concat, pack

# list.prepend
> Puts an item at the front of a list.
Handy for commands: `list.prepend VOLT` makes `VOLT 5 0.1` out of `5 0.1`.

arg: item | | what to put first; also the right inlet
see: list.append, route, pack, scpi

# list.concat
> Joins two lists into one.
The list on the left inlet fires; the one on the right waits and is put behind it.

see: list.append, wave.concat, trigger

# list.find
> Where in a list is this item?
Gives its place, counted from 0, or −1 when it is not there.

arg: item | | what to look for; also the right inlet
tip: Take the value from another list at the same place with `list.get`: a small table.
see: list.get, select, dict.get

# list.get
> One item of a list, by its place.
Counted from 0. Negative numbers count from the end, −1 is the last one.

arg: index | | the place; also the right inlet
tip: A place outside the list is an error on the box. `get` sends such a list to its right outlet instead.
tip: With a `metro` and a `counter` on the right inlet it plays a list step by step.
see: get, list.set, unpack, array.get

# list.set
> Replaces one item of a list.
arg: index | | the place, from 0; negative ones from the end
arg: item | | the new item
see: list.get, list.append, dict.set

# list.slice
> A part of a list.
From the item `start` up to, but not including, the item `end`.

arg: start | | the first item, from 0; negative ones from the end
arg: end | the end | the first item that is left out
tip: The last three: `list.slice -3`. Without the first: `list.slice 1`.
see: list.get, array.slice

# list.len
> How many items a list has.
tip: A single value counts as a list of one.
see: array.len, dict.len, iter

# list.reverse
> The list from back to front.
tip: A sweep there and back: `list.range`, `list.reverse` and `list.concat`.
see: list.sort, list.concat

# list.sort
> Puts a list in order.
Numbers by value, then words by the alphabet.

attr: desc | off | the largest first
see: list.reverse, list.find, median

# list.range
> A list of evenly spaced numbers: the points of a sweep.
`list.range 5 0 0.25` gives 0, 0.25, 0.5, 0.75, 1.

arg: N | 10 | how many numbers
arg: start | 0 | the first one
arg: step | 1 | the distance
msg: a number | so many numbers this time
msg: bang | the list again
tip: From a to b in N points, the step is (b − a) / (N − 1).
see: for, iter, list.get
