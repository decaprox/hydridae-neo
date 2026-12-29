# @gen
attr: rate | 100 | samples a second. 0 means no clock of its own: every bang gives the value of this moment
attr: amp | 1 | the wave is multiplied by this
attr: offset | 0 | this is added to the wave
attr: block | 0 | 0 sends number after number; N sends waveforms of N samples, for `plot`, `scope` and the `array` nodes
attr: autostart | off | start with the patch
msg: bang, start, any number but 0 | start
msg: stop, 0 | stop
msg: reset | back to the beginning of the wave

# gen.sin
> A sine wave: a test signal, a slow setpoint, a pretend sensor.
It counts its own time, no `metro` is needed. Without `@block` it sends single numbers, good for a `chart`, a `gauge` or an analog output. With `@block 200` it sends whole pieces of the signal, good for `plot` and for a spectrum.

arg: freq | 1 | frequency, Hz
attr: phase | 0 | where in the period to begin, 0 to 1 (0.25 is the top of the sine)
use: gen
tip: Take at least ten samples for a period, otherwise the wave looks broken: 5 Hz wants `@rate 50` or more.
tip: `@amp 40 @offset 50` gives a wave between 10 and 90.
see: gen.tri, gen.square, gen.phase, gen.waveform, chart, array.fft

# gen.tri
> A triangle wave: up and down in straight lines.
Good for a slow sweep there and back, for example to see hysteresis. It begins at 0, rises to 1, falls to −1 and returns.

arg: freq | 1 | frequency, Hz
attr: phase | 0 | where in the period to begin, 0 to 1
use: gen
tip: One sweep from 0 to 5 V and back in 20 seconds: `gen.tri 0.05 @amp 2.5 @offset 2.5 @phase 0.75`.
see: gen.sin, gen.phase, gen.square, line

# gen.square
> A square wave: a value that jumps between two levels.
For switching something on and off in a rhythm, and for looking at how a system answers a step. `@duty` sets what part of the period is high.

arg: freq | 1 | frequency, Hz
attr: duty | 0.5 | the part of the period at the high level, 0 to 1; also the third inlet
attr: phase | 0 | where in the period to begin, 0 to 1
use: gen
tip: The levels are −1 and 1. For 0 and 1 write `@amp 0.5 @offset 0.5`.
see: gen.sin, gen.tri, metro, toggle

# gen.phase
> A ramp from 0 to 1 that begins again: a sawtooth.
Use it as the position inside a period and make your own wave from it with `expr`, or as a repeated sweep in one direction.

arg: freq | 1 | periods a second
attr: phase | 0 | where to begin, 0 to 1
use: gen
tip: `gen.phase` into `expr sin(2 * pi * x) + 0.2 * sin(6 * pi * x)` is a sine with a third harmonic.
see: gen.sin, gen.tri, expr, gen.waveform

# gen.waveform
> Plays back samples: a recorded signal or a shape of your own.
Send an array, a waveform or a list of numbers to the right inlet. A waveform is played with its own speed, an array or a list with `@rate`.

attr: loop | 1 | 1 plays round and round, 0 plays once and holds the last sample
attr: phase | 0 | where to begin, 0 to 1
use: gen
tip: Replay yesterday's measurement: `csv.read` with `@as dict`, then `get volts`, then the right inlet.
tip: Nothing comes out until there is data on the right inlet.
see: gen.sin, csv.read, waveform, wave.slice
