# Tutorial: measure a curve with SCPI

You will step the voltage of a power supply, wait for it to settle, measure the current, draw the curve and save it.

## Without an instrument

The repository has a pretend supply with a diode on its output. Start it in its own terminal:

```bash
python3 examples/guide/sim/scpi_diode.py
```

Then open [03-sweep.hyp](../../examples/guide/03-sweep.hyp), go to the panel (`Ctrl+Tab`) and press **start**. In four seconds you have the curve of a diode, and `sweep.csv` with 21 points in the folder of the engine.

![The curve of a diode on the panel](images/sweep-panel.png)

## How it works

![The patch of the sweep](images/sweep.png)

**Start.** The button goes into `t b b b b`, which works right to left: switch the output on, clear the old curve, set the counter to its beginning, start the metronome. This is what a `trigger` is for: a procedure, step by step.

**One step** every 200 ms:

1. `counter 0 20` gives the number of the step, `* 0.04` makes volts of it.
2. `t b f f` first stores the voltage in `float`, for later. Then it sends the command `VOLT 0.04`. Then it starts `delay 100`.
3. After 100 ms the voltage has settled, and `message MEAS:CURR?` asks for the current. A command that ends in `?` is a question: its answer comes out of `scpi`.
4. The answer goes to the right inlet of `pack`, then the stored voltage to the left one. The pair goes to the graph and to the file.

**The end.** After step 20 the counter sends a bang from its right outlet. It stops the metronome and, when the last answer has come, switches the output off.

Why not `for`? It would send all 21 voltages in the same moment, and the supply would have no time to follow.

## Your instrument

1. Put its address into the `scpi` box: `scpi tcp:192.168.1.20` (port 5025 is usual) or, over USB, `scpi usbtmc:/dev/usbtmc0`.
2. Ask who it is. The answer to `*IDN?` appears next to the node:

   ```hyd
   [message *IDN?] → [scpi tcp:192.168.1.20] → [print answer]
   ```

3. Check the commands in its manual. `VOLT`, `OUTP ON` and `MEAS:CURR?` are common, but not everywhere.
4. **Set the current limit on the instrument itself** before you press start. A patch is not a safety device.

For two instruments, a supply and a multimeter, use two `scpi` nodes. The commands of each go in strict order, but the two do not wait for each other: keep the `delay` between setting and measuring.
