# wave.info
> What a waveform says about itself.
The number of samples, the time between two, the length in seconds, the time when it began and the unit.

tip: The start is in nanoseconds since 1970: divide by 1e9 for seconds.
see: array.len, waveform, wave.dt

# wave.samples
> The bare samples of a waveform, without the time.
see: wave.times, array.tolist, waveform

# wave.times
> The time of each sample, in seconds from the start.
With `wave.samples` it makes the two columns for a file.

see: wave.samples, csv.write

# wave.dt
> Sets the time between two samples.
Makes a waveform of an array, or corrects a time axis. The samples stay as they are.

arg: dt | | seconds between two samples; also the right inlet
see: waveform, array.resample, wave.info

# wave.slice
> Cuts a piece out of a waveform, by seconds.
The piece remembers when it began.

arg: from | | start, in seconds from the beginning
arg: to | the end | end, in seconds
tip: Cut the settling time off: `wave.slice 0.5`.
see: array.slice, wave.concat

# wave.concat
> Puts one waveform behind another.
The left one fires and gives the time step. Both should have the same.

tip: If the rates differ, bring them together first with `array.resample`.
see: wave.slice, list.concat, collect
