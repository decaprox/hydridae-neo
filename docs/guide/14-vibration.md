# Tutorial: find a frequency in a signal

A machine shakes. At what frequency, and which part of it? You will take a second of the signal, make its spectrum and read the peaks.

Open [03-vibration.hyp](../../examples/guide/03-vibration.hyp). `p pretend-sensor` is a machine at 47 Hz, a fan at 120 Hz and noise, 1000 samples a second.

![A second of the signal, and its spectrum with two peaks](images/vibration-panel.png)

In the signal you see only a mess. In the spectrum there are two peaks. Turn **fan**: one peak moves, the other stays. That is how you find which part shakes: change one thing and see which peak follows.

## How it works

![The patch of the spectrum](images/vibration.png)

1. `collect 1000` waits for 1000 samples and sends them on as one waveform. It measures the time between samples itself.
2. `array.fft` makes the spectrum. A sine of amplitude 1 gives a peak of height 1.
3. `array.peaks @threshold 0.2 @distance 5` finds the peaks: higher than 0.2, and at least 5 points apart. Its first outlet gives their frequencies, in Hz.

## Two rules to remember

**The step of the spectrum is one divided by the length of the block.** A block of one second tells 47 Hz from 48. To tell 47.0 from 47.1, collect 10 seconds.

**You can see only up to half of the sampling rate.** Here it is 500 Hz. A faster signal does not vanish: it shows up at a frequency where nothing shakes. Turn **fan** to 300, then to 930:

<!-- trace: examples/guide/03-vibration.hyp 2000 examples/guide/scripts/vibration.txt -->
```text
peaks, Hz: 47.0 300.0
peaks, Hz: 47.0 70.0
```

There is nothing at 70 Hz. It is 1000 − 930. If you are not sure of a peak, change the sampling rate: a true one stays where it is.

## Your sensor

Connect its numbers to `collect` in place of `p pretend-sensor`. An accelerometer or a microphone must be sampled at even intervals and at more than twice the highest frequency in the signal, so read it on a board and not one value at a time from the computer.

- **Results more often**: `collect 1000 @hop 200` sends the last 1000 samples after every 200.
- **A constant in the signal**, such as gravity in an accelerometer, makes a peak at 0 Hz. Leave it out when you read the peaks.
- **Weak peaks next to strong ones**: `array.fft @db` shows the amplitude in decibels.

## Next

[A box of your own](15-library.md): keep such a chain for other patches.
