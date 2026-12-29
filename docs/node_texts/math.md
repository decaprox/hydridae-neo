# @op
arg: right-operand | 0 | the second number; also the right inlet
msg: a number on the left inlet | compute
msg: a list of two numbers | both numbers at once, then compute
msg: bang | compute again with the numbers it has

# +
> Adds two numbers.
The left number computes, the right one waits for it. A fixed number goes into the box: `+ 10`.

use: op
tip: Two signals: the sum is computed only when the **left** one comes. A `trigger` keeps them together.
tip: More than one operation? One `expr a * 2 + b` is easier to read than four boxes.
see: -, *, expr, trigger

# -
> Subtracts the right number from the left one.
For a zero point: `- 0.35` takes the offset of a sensor away.

use: op
tip: To zero at the press of a button, send the present value to the right inlet: `valve` or `float` in between.
see: +, deriv, expr

# *
> Multiplies two numbers.
The simplest calibration: a divider by 11 is `* 11`.

use: op
tip: Gain and offset together are `scale`, or `expr x * 11 + 0.02`.
see: /, scale, expr

# /
> Divides the left number by the right one.
The result always has a point: 7 / 2 is 3.5.

use: op
tip: Dividing by zero is no error: it gives `inf`, and 0 / 0 gives `nan`. A `case` can catch them.
see: *, %, expr

# %
> The remainder of a division.
`% 3` runs 0, 1, 2, 0, 1, 2. So it picks every N-th event.

use: op
tip: Every tenth value: `counter`, `% 10`, `select 0`.
see: /, counter, select

# pow
> Raises the left number to the power of the right one.
`pow 2` is the square, `pow 0.5` the square root.

use: op
tip: The root of a negative number is `nan`.
see: *, expr

# min
> The smaller of two numbers.
With an argument it is a ceiling: `min 5` lets nothing above 5 through.

use: op
tip: The smallest of the *last* values is another node: `minmax`.
see: max, clip, minmax

# max
> The larger of two numbers.
With an argument it is a floor: `max 0` turns negative readings into 0.

use: op
tip: The largest of the *last* values is another node: `minmax`.
see: min, clip, minmax

# ==
> True when two numbers are equal.
The answer is true or false. It lights a `led` and opens a `valve`.

use: op
tip: Measured values are hardly ever exactly equal. Ask for a small distance: `expr abs(x - 5) < 0.01`.
tip: Words are compared by `select`.
see: !=, select, change

# !=
> True when two numbers are different.
The opposite of `==`.

use: op
see: ==, change, select

# <
> True when the left number is less than the right one.
For limits: `< 20` is true when it is too cold.

use: op
tip: Add a `change`, and you get one message when the limit is crossed, not one for every reading.
see: <=, >, case, change

# <=
> True when the left number is less than the right one or equal to it.
Like `<`, but the limit itself counts.

use: op
see: <, >=, case

# >
> True when the left number is greater than the right one.
For limits and alarms: `> 60` into a red `led`.

use: op
tip: Near the limit noise makes it flicker. Smooth the signal first, or use two limits as in [Tutorial: hold a temperature](../12-heater.md).
see: >=, <, case, led

# >=
> True when the left number is greater than the right one or equal to it.
Like `>`, but the limit itself counts.

use: op
see: >, <=, case

# &&
> True when both are true.
For conditions that must hold together: the door is closed *and* the temperature is right. Zero is false, everything else is true.

use: op
tip: Only the left inlet computes. If either side may change, send each through a `trigger` that also bangs the left inlet.
see: ||, ==, valve

# ||
> True when at least one is true.
For alarms with several causes.

use: op
tip: Only the left inlet computes. If either side may change, send each through a `trigger` that also bangs the left inlet.
see: &&, ==

# expr
> A formula in a box.
Write it as on paper: `expr sqrt(a^2 + b^2)`. Every name becomes an inlet, in the order of appearance, and the first one computes.

It takes whole arrays too: `expr x * 2` doubles every sample, no loop is needed.

arg: formula | | operators `+ - * / % ^`, comparisons `== != < <= > >=`, `&& || !`, and `test ? a : b`
attr: in | | the order of the inlets: `@in b a`
msg: a value on the first inlet | compute
msg: bang | compute again
tip: Functions: `sin cos tan asin acos atan atan2 sinh cosh tanh sqrt cbrt exp ln log10 log2 pow hypot abs sign floor ceil round trunc frac min max clamp lerp step deg rad db undb`. Constants: `pi e`.
tip: Two digits after the point: `expr round(x * 100) / 100`.
tip: A formula with a comma, a quote or `@` in it is safer inside quotes: `expr "max(x, 0)"`.
see: formula, scale, py, +

# formula
> Several formulas in one box, shown like in a book.
Each line gives a name to a result: `watts = volts * amps`. Names that are only read are the inlets, names that are assigned are the outlets. A line can use the results of the lines above it.

arg: name = expression; … | y = x | short ones fit into the box; longer ones are written in the inspector, one on a line
attr: in | | the order of the inlets
tip: A name with `_` at the beginning is a private step: it gets no outlet.
tip: The functions are those of `expr`.
see: expr, py

# scale
> Turns one range into another: 0…4095 into 0…3.3 V.
Give the two ends of the input and the two ends of the output. In between it is a straight line. It works on numbers and on whole arrays.

arg: in-lo | 0 | the low end of the input
arg: in-hi | 1 | the high end of the input
arg: out-lo | 0 | what the low end becomes
arg: out-hi | 1 | what the high end becomes
attr: clip | off | stop at the ends of the output range
tip: A 4–20 mA sensor for 0…10 bar: `scale 4 20 0 10`.
tip: The other way round is allowed: `scale 0 1 100 0`.
tip: Two points of a calibration are all it needs: what the sensor said, and what was true.
see: clip, expr, *, formula

# clip
> Keeps a number between two limits.
What is below becomes the lower limit, what is above the upper one. Put it before anything that can break: a power supply, a heater, a motor.

arg: lo | 0 | the lower limit
arg: hi | 1 | the upper limit
tip: It does not say that it has cut. For a warning use `case`.
see: scale, min, max, pid

# mean
> The mean of the last N values: calms a noisy reading.
It gives a result for every value from the first one on, so a chart shows no gap at the start.

arg: N | 10 | how many values; also the right inlet
msg: clear | forget all values
tip: With N values the result lags about N/2 values behind. More calm costs more delay.
tip: A single wild value pulls the mean. Against spikes use `median`.
see: median, ema, std, array.stats

# median
> The middle one of the last N values: throws spikes out.
One wild reading does not change it at all. That is what makes it better than `mean` for a loose contact or a lost bit.

arg: N | 10 | how many values; 3 or 5 are enough against single spikes
msg: clear | forget all values
tip: First `median 5` against the spikes, then `ema` for a smooth line.
see: mean, ema, cv.median

# rms
> The effective value of the last N numbers.
The root of the mean of the squares: what counts for the power of an alternating signal. A sine with amplitude 1 gives 0.707.

arg: N | 10 | how many values; take a whole number of periods
msg: clear | forget all values
tip: If a part of a period is cut off, the value swings. At 100 samples a second and 1 Hz take 100, 200, 300.
see: mean, std, array.stats

# std
> How much the last N values scatter: the standard deviation.
A number for the noise. It also answers "has it settled?": when it falls below a limit, the reading is steady.

arg: N | 10 | how many values
msg: clear | forget all values
tip: It divides by N, not by N − 1. For small N the two differ.
tip: Wait until it is steady: `std 20`, `< 0.01`, `change`, `select 1`.
see: mean, rms, array.stats, histogram

# minmax
> The smallest and the largest of the last N values.
Minimum on the left, maximum on the right. For the range of a signal, or to remember a peak.

arg: N | 10 | how many values
msg: clear | forget all values
tip: The difference of the two outlets is the peak-to-peak value.
see: min, max, array.stats, std

# ema
> Smooths a signal with one number to turn.
Every new value moves the result by the part `alpha` of the distance. Small values smooth more and lag more. It needs no memory of old values, so it is cheap even at high rates.

arg: alpha | 0.1 | 0 to 1; 1 does nothing, 0.1 smooths a lot. Also the right inlet
msg: reset | the next value starts afresh
tip: `ema 0.1` calms about as much as `mean 19`.
tip: The speed depends on how often values come. At twice the rate halve `alpha`.
see: mean, median, lab.ema

# deriv
> How fast a value changes, per second.
It knows the time between the values by itself, so the result is right even when they do not come evenly.

msg: reset | forget the last value
tip: It makes noise large. Smooth the signal before it.
tip: For an array or a waveform use `array.deriv`.
see: integ, array.deriv, pid

# integ
> Adds up a value over time: watts to joules, flow to volume.
The area under the signal, with the time in seconds.

msg: reset | back to zero
tip: Watt hours: divide by 3600.
tip: A small offset grows without end. Take the zero away first with `-`.
see: deriv, array.integ

# line
> Goes to a value slowly.
Send `10 500`, and the output walks to 10 in half a second. A single number jumps. So a setpoint moves without a kick.

arg: initial | 0 | the value at the start
arg: grain-ms | 20 | time between two steps
msg: target time | go there in so many milliseconds
msg: a number | jump
msg: stop | stay where you are
tip: Send a new target on the way, and it goes there from where it is, without a jump.
see: delay, gen.tri, pid

# pid
> Holds a value: a temperature, a pressure, a speed.
The left inlet takes the measurement, and every measurement gives a new output for the heater or the valve. The setpoint and the three gains can change at any time. The whole story with an emergency stop is in [Tutorial: hold a temperature](../12-heater.md).

arg: kp | | how hard it answers to the present error
arg: ki | 0 | how fast it removes what is left of the error
arg: kd | 0 | how much it brakes when the value moves fast
attr: min | | the lowest output, for example 0 for a heater
attr: max | | the highest output
msg: a number on the left inlet | a measurement: compute the output
msg: reset | forget the past, after a pause for example
tip: Always give `@min` and `@max`. Then it also knows when the heater is at its limit, and does not overshoot after a long way.
tip: To find the gains, begin with `ki` and `kd` 0. Raise `kp` until it starts to swing, take half of it, then add a little `ki`.
tip: Measure at a steady rate, with a `metro`.
see: clip, line, metro, deriv

# random
> A random number for every bang.
Between the two limits, all equally likely. For test signals, noise and dice.

arg: lo | 0 | the lower limit
arg: hi | 1 | the upper limit; it is never reached
attr: int | off | whole numbers only
msg: anything | a new number
msg: seed N | begin a sequence that is the same every time
tip: A die is `random 1 7 @int`: the 7 never comes.
tip: The sum of a few of them looks like natural noise, as in the example of `histogram`.
see: metro, uzi, histogram
