# float
> Remembers one number and gives it back on a bang.
A number on the left is stored and sent on. A number on the right is only stored. A bang on the left sends what is stored. That is how a value that arrives at one moment is used at another.

arg: initial | 0 | the number it holds at the start
msg: a number | store it and send it
msg: bang | send the stored number
msg: a number on the right inlet | store it, send nothing
tip: Need the same number in several places of the patch without wires? Use `value`.
see: int, value, pack, delay

# int
> Remembers one whole number.
Works like `float`, but cuts off the part after the point: 7.9 becomes 7.

arg: initial | 0 | the number it holds at the start
msg: a number | cut it to a whole number, store it and send it
msg: bang | send the stored number
msg: a number on the right inlet | store it, send nothing
tip: It cuts, it does not round. For rounding use `expr round(x)`.
see: float, counter, expr
