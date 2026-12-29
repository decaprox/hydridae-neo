# Tutorial: log readings to a file

You will show the readings of an instrument, and write them to a CSV file with their time while a switch is on.

Open [03-logger.hyp](../../examples/guide/03-logger.hyp). It works without an instrument: `p pretend-meter` makes numbers near 1.5.

![The logger: a pretend meter, a chart, a switch and a CSV file](images/logger.png)

## How it works

1. The reading goes to three places: the display, the chart and the switch **record**. The order does not matter here, so there is no `trigger`.
2. `valve` lets values through only while it is on.
3. `py stamp` puts the time in front of the reading and makes a row, a list of two values. It is four lines of Python: select it and look at the inspector.
4. `csv.write readings.csv @header time,volts` adds the row to the file. The header is written once, when the file is new.

Go to the panel (`Ctrl+Tab`), click **record**, wait, and click it again.

![The panel of the logger](images/logger-panel.png)

The file is in the folder where you started the engine. Each row is on the disk at once, so a power cut loses nothing that was written. The file is only added to, never cleared; send `open other.csv` to `csv.write` to go on in another file.

## Your instrument

Delete `p pretend-meter` and connect one of these in its place.

**A Bluetooth multimeter** (OWON OW18B, OW18E, B35T+, B41T+). Switch its Bluetooth on; the node finds it by itself.

```hyd
[ow18b] → [display @decimals 4]
```

**A device that prints lines over a serial port**, such as `temp 21.5`. The line comes as text, so a short `py` turns it into a number:

```hyd
[serial /dev/ttyUSB0 9600] → [py parse] → [display]
```

```python
def fire(line):
    return float(line.split()[1])
```

**An instrument with SCPI**: ask it on every tick of a metronome.

```hyd
[metro 1000 @autostart] → [message MEAS:VOLT?] → [scpi tcp:192.168.1.20] → [display]
```

A reading that comes too often can be thinned: `metro` with a `float` takes the last value once a second. Connect the reading to the **right** inlet of `float` and the metronome to the left one.

## Next

[Measure a curve with SCPI](04-sweep.md), or [show the data on another computer](10-laboratory.md).
