# Recipes

A line shows boxes and the wires between them, from the first outlet to the first inlet. Select a node and press `F1` for an example of it.

## Data

### Smooth a noisy signal

```hyd
[random] → [mean 10] → [chart]
[random] → [ema 0.1] → [chart]
[random] → [median 5] → [chart]
```

`median` against single spikes, `mean` against even noise, `ema` when you want to turn a knob: its right inlet sets how strong it is.

### Turn a raw reading into units

```hyd
[number] → [scale 0 4095 0 3.3] → [display @unit V]
[number] → [expr (x - 0.5) * 100] → [display @unit °C]
```

### Show a spectrum

Collect a block of samples, then transform it. The step of the spectrum is one divided by the length of the block in seconds. More in [Find a frequency in a signal](14-vibration.md).

```hyd
[metro 2 @autostart] → [random -1 1] → [collect 500] → [array.fft] → [plot]
```

### Save what a chart shows

Right-click the chart in the patch and choose **Save data as CSV…**. It saves every point, not only what is drawn. To keep more than the last `@span` seconds, add `@keep all`.

### Read a CSV file

```hyd
[loadbang] → [csv.read data.csv @as dict] → [get volts] → [plot]
```

`@as dict` gives an array for each column, by the name in the header.

## Control

### Hold a temperature

The measurement goes into the left inlet, the setpoint into the second one. `@min` and `@max` are what the heater can take.

```hyd
[number @label measured] → [pid 0.4 0.5 0 @min 0 @max 1] → [bar]
```

The tutorial [Hold a temperature](12-heater.md) has a heater to try it on, and a switch-off when it is too hot. Have a limit in the hardware too: a thermal fuse works when the computer does not.

### Go to a value slowly

```hyd
[message 5 2000] → [line] → [display]
```

The message means "to 5, in 2000 ms".

### Switch at a level, without chatter

A single comparison switches back and forth near the level. Use two levels, and let nothing through in between:

```hyd
[number] → [case <20 >22 *]
[message 1] → [toggle @label heater]
[message 0] → [toggle @label heater]
```

Connect the first outlet of `case` to `message 1`, the second to `message 0`, and both messages to one `toggle`. The last outlet stays free.

### Do steps one after another

A `trigger` does them at once, in order. With pauses, make a chain of delays:

```hyd
[button] → [delay 500] → [delay 500] → [print "one second later"]
```

Take a wire to the work of each step from the outlet of its `delay`. For a programme with a table of steps and a stop, see [Run an experiment by steps](13-steps.md).

### Raise an alarm once

```hyd
[number] → [> 80] → [change] → [select true] → [print "too hot"]
```

`change` lets the alarm through only when the state changes.

## Connections

### Talk to a device with its own binary protocol

```hyd
[message 1 500] → [pack.bin >BH] → [serial /dev/ttyUSB0 115200 @framing raw]
```

`pack.bin` and `unpack.bin` use the formats of Python's `struct`.

### Read a Modbus register

```hyd
[metro 1000] → [message read holding 100 1 f32] → [modbus tcp:192.168.1.30] → [display]
```

### Send values to MQTT, and get them

```hyd
[slider] → [mqtt.pub lab/setpoint @broker 192.168.1.5:1883]
[mqtt.sub lab/temperature @broker 192.168.1.5:1883] → [display]
```

A password goes into the environment variable `HYD_MQTT_PASSWORD` of the engine, not into the patch.

### Let a script read a value

```hyd
[number] → [http.server 8080 @bind 127.0.0.1]
```

`curl http://127.0.0.1:8080` then returns the last value as JSON.

### Take a picture every minute

```hyd
[camera @source test] → [image.record timelapse @every 60]
```

## Patches

### Set values at the start

```hyd
[loadbang] → [message 0.5] → [slider]
```

To have a widget remember its value in the file, add `@persist true` to it.

### Keep several sets of values

Use presets: the button with three sliders at the top. `Ctrl+Shift+1` stores the values of all controls, `Ctrl+1` recalls them.

### Use a part of a patch again

Save it as its own file with `inlet` and `outlet` nodes, for example `libs/scale-offset.hyp`. The file is now a node: type `scale-offset`. In it, `#1` and `#2` stand for the arguments of the box. When you change the file, all patches that use it change. The tutorial [A box of your own](15-library.md) makes one.

### Make eight of the same

```hyd
[clone 8 mathx/tally] # needs: hyd --lib examples/libs
```

`clone` makes copies of an abstraction. Its first inlet chooses the copy, 0 means all.
