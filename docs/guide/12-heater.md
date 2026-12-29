# Tutorial: hold a temperature

You will hold a temperature with a PID controller, and make the patch switch the heater off when it gets too hot.

Open [03-heater.hyp](../../examples/guide/03-heater.hyp). It needs no hardware: `p pretend-heater` stands in for a heater and its thermometer. Go to the panel (`Ctrl+Tab`) and turn **heat** on.

![The panel: the temperature rises to 60 degrees and stays there](images/heater-panel.png)

In 20 seconds the temperature is at 60 °C, and it stays there. Move **setpoint** and watch it follow.

## How it works

![The patch of the heater](images/heater.png)

**The loop.** Ten times a second a temperature comes out of `p pretend-heater`, goes through `valve` into `pid`, and `pid` answers with a power from 0 to 100 %. The power goes back to the heater. The inlet for the power is a cold one, so the loop does not run away: the power waits there for the next tick.

**The three numbers** of `pid 4 0.4 0`:

1. `4`: how hard to push. 10 degrees too cold give 40 % of power.
2. `0.4`: what to add for every second that it is still 1 degree too cold. Without it the temperature stops a little below the setpoint.
3. `0`: how much to brake when it changes fast. Slow heaters rarely need it.

`@min 0 @max 100` are the limits of the heater. With them `pid` also stops adding while the heater is already at its limit.

**The switch.** Turning **heat** on opens the `valve` and sends the setpoint to `pid`. Turning it off closes the `valve`, makes `pid` forget the past and sends the power 0. Without that last message the heater would stay at the power it had.

**Too hot.** `> 90` says true or false ten times a second, `change` lets only a change through, and `select true` turns the switch off. It stays off until you turn it on.

Try it: set 95. The temperature reaches 90 and the log says:

<!-- trace: examples/guide/03-heater.hyp 130000 examples/guide/scripts/heater.txt -->
```text
too hot: heater off
```

## Your heater

Replace `p pretend-heater` with your thermometer and your output. With an [ESP32](05-esp32.md), a pin in the mode `pwm` drives the heater through a transistor or a solid-state relay, and takes 0 to 1:

```hyd
[pid 4 0.4 0 @min 0 @max 100] → [scale 0 100 0 1] → [display]
```

To find the numbers for `pid`:

1. Set the second and the third to 0. Raise the first until the temperature begins to swing, then take half of it.
2. Raise the second slowly until the temperature reaches the setpoint in a time you can live with.
3. If it goes too far above the setpoint, take less of the second.

**The patch is not a safety device.** The heater keeps its last power when the computer stops or the cable falls out. Put a thermal fuse or a thermostat on the heater itself, and do not leave a new patch alone.

## Next

[Run an experiment by steps](13-steps.md): change the setpoint by a programme.
