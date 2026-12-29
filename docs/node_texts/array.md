# array.from
> Makes an array from a list of numbers.
An array is a row of numbers kept tightly together. It is what plots and the `array` nodes like best, and it is much faster than a list when there are thousands of them.

tip: Most `array` nodes take a list of numbers as it is. You need `array.from` when you want the array itself.
see: array.tolist, waveform, collect

# array.tolist
> Makes a list from an array.
For nodes that work with lists, such as `unpack` and `iter`.

tip: Thousands of samples as a list are slow. Take the part you need first, with `array.slice`.
see: array.from, unpack, iter

# array.get
> One sample of an array.
arg: index | | the place, from 0; −1 is the last one
see: array.slice, list.get

# array.len
> How many samples there are.
see: wave.info, list.len

# array.slice
> A part of an array, by the number of the sample.
arg: start | | the first sample, from 0; negative ones from the end
arg: end | the end | the first sample that is left out
tip: To cut a waveform by seconds use `wave.slice`.
see: wave.slice, array.get, list.slice

# array.resample
> The same curve with another number of samples.
Points in between are put on a straight line. A waveform keeps its length in seconds.

arg: N | | how many samples to make
tip: When you make a signal much shorter, fast wiggles turn into false slow ones. Smooth it first.
see: array.slice, wave.dt

# array.deriv
> The slope of a whole curve.
Has as many samples as the input. For a waveform the result is per second, for a plain array per sample.

tip: Noise becomes large. Smooth first.
see: deriv, array.integ, array.peaks

# array.integ
> The area under a curve, sample by sample.
The last sample is the whole area. For a waveform the time counts in seconds.

tip: The whole area only: `array.integ`, `array.get -1`.
see: integ, array.deriv

# array.fft
> The spectrum of a signal: which frequencies are in it.
Give it a block of samples, best from `collect` or from a generator with `@block`. For a waveform the axis of the result is in hertz, ready for a `plot`. The height is the amplitude: a sine of 2 V gives a peak of 2.

The tutorial is [Find a frequency in a signal](../14-vibration.md).

attr: window | hann | `hann`, `hamming`, `blackman` or `none`: softens the ends of the block, so that a peak does not smear out
attr: db | off | the height in decibels, to see small peaks beside large ones
tip: The finest step is 1 / (length of the block in seconds). To tell 50 Hz from 51 Hz you need at least a second.
tip: The highest frequency is half the sample rate. Anything faster shows up in a false place.
tip: A large peak at 0 Hz is the mean value. Take it away before.
see: array.peaks, collect, plot, gen.sin

# array.peaks
> Finds the peaks of a curve.
The left outlet gives where they are, the right one how high. For a waveform or a spectrum "where" is in seconds or hertz.

attr: threshold | | only peaks at least so high
attr: distance | 1 | the smallest number of samples between two peaks; of two that are closer, the higher one stays
tip: Too many peaks? Raise `@distance` first, then `@threshold`.
see: array.fft, array.stats, array.deriv

# array.stats
> Mean, RMS, minimum, maximum and deviation of a block, all at once.
Five outlets, one for each.

tip: For numbers that come one by one there are `mean`, `rms`, `minmax` and `std`.
see: mean, std, rms, minmax

# collect
> Gathers single numbers into waveforms.
After N numbers a waveform comes out. It measures by itself how far apart they came, so the time axis is right. The step between a sensor and a spectrum.

arg: N | | samples in each waveform
attr: hop | N | send a waveform every so many samples; less than N makes them overlap
attr: unit | | the unit, for the axis: `@unit V`
msg: clear | throw away what is gathered
tip: 1024 samples at 100 a second mean waiting ten seconds. With `@hop 100` there is a new one every second.
see: ring, array.fft, waveform, wave.info

# ring
> Keeps the last N numbers and gives them when asked.
Numbers go in quietly; a bang sends them as an array, the oldest first. For the question "what happened just before that?".

arg: N | | how many numbers to keep
msg: a number | keep it
msg: bang | send the array
msg: clear | forget all
tip: Let an alarm bang it, and you have the seconds before the alarm.
see: collect, chart, histogram

# waveform
> Gives an array a time axis.
A waveform is an array that knows how far apart its samples are. Then plots show seconds, spectra show hertz, and derivatives are per second.

arg: dt-seconds | | time between two samples: 0.001 for 1000 a second
attr: unit | | the unit of the samples: `@unit V`
tip: Data of an oscilloscope as a list: `waveform` with the dt that the instrument reports.
see: wave.dt, collect, wave.info, plot
