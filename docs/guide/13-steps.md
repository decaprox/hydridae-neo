# Tutorial: run an experiment by steps

You will make a programme: 25 °C for two seconds, 50 °C for three, 80 °C for three, then back to 25. It has a **start** and a **stop**.

Open [03-steps.hyp](../../examples/guide/03-steps.hyp), go to the panel (`Ctrl+Tab`) and press **start**.

![The panel: the setpoint goes up in steps](images/steps-panel.png)

The log says what happens:

<!-- trace: examples/guide/03-steps.hyp 9000 examples/guide/scripts/steps.txt -->
```text
setpoint: 25.0
setpoint: 50.0
setpoint: 80.0
steps: finished
setpoint: 25.0
```

## How it works

![The patch of the steps](images/steps.png)

1. **start** resets `counter` and gives it a bang. It counts 0.
2. `select 0 1 2 3` has an outlet for each number. The outlet for 0 leads to the message `25 2000`: the step is 25 degrees, 2000 ms.
3. `unpack` takes the step apart. First, from the right, the time goes to `delay` and starts it. Then the temperature goes out as the setpoint.
4. When the time is over, `delay` sends a bang to `counter`. It counts 1, and the next step begins.
5. The number 3 has no step. It says `finished` and goes back to 25 degrees.

So the patch is waiting most of the time, and every part of it answers at once. This is why there is no node "sleep".

**stop** sends `stop` to `delay`, so the next step never comes, and brings the setpoint back to 25 degrees. Three seconds after the start:

<!-- trace: examples/guide/03-steps.hyp 9000 examples/guide/scripts/steps-stop.txt -->
```text
setpoint: 25.0
setpoint: 50.0
setpoint: 25.0
steps: stopped
```

Give every programme a **stop**, and let the stop and the end lead to the same safe state.

## Change it

- **Other numbers**: write them into the messages. An hour is `3600000`.
- **One more step**: write `4` at the end of the `select` box, make a message for the outlet of 3, and move the wire of the end to the outlet of 4.
- **A ramp instead of a jump**: put `line` after the setpoint. A list of two numbers means "go there in this time", in ms:

  ```hyd
  [message 80 60000] → [line] → [display]
  ```

- **Measure in every step**: take a wire from `delay` to the measurement as well. It comes at the end of a step, when the value has settled. With a `trigger` after `delay`, measure first and count second.

## With a real heater

Connect the setpoint to the second inlet of `pid` in the patch [that holds a temperature](12-heater.md). A step then lasts from the moment it begins, not from the moment the temperature is reached, so give the heater time.

## Next

[Find a frequency in a signal](14-vibration.md).
