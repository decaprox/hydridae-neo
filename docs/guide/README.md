# Hydridae user guide

For people who know their instruments and want them to work together. You do not need to know Max, Pure Data or programming.

1. [The first 15 minutes](01-first-steps.md): start the program, build a patch, put it on a panel. No hardware.
2. [How a patch thinks](02-how-a-patch-thinks.md): what goes along the wires and in what order. Read it once and most surprises go away.
3. Tutorials, each with a patch you can open:
   - [Log readings to a file](03-logger.md)
   - [Measure a curve with SCPI](04-sweep.md)
   - [An ESP32 with a sensor and a light](05-esp32.md)
   - [Measure with a camera](06-camera.md)
   - [Hold a temperature](12-heater.md)
   - [Run an experiment by steps](13-steps.md)
   - [Find a frequency in a signal](14-vibration.md)
   - [A box of your own](15-library.md)
   - [Your own node in Python](07-python.md)
4. **[Nodes](nodes/README.md)**: every node with a picture, an example, its settings and what is good to know.
5. [Recipes](08-recipes.md): short answers to "how do I…".
6. [The editor and the panel](09-editor.md): keys, gestures, presets.
7. [In the laboratory](10-laboratory.md): an engine that runs by itself, access over the network, security.
8. [When it does not work](11-troubleshooting.md), and what was tried on real hardware.

Every node is described in the [node reference](../nodes.md). In the editor, select a node and press `F1` for an example of it.

The patches are in [examples/guide](../../examples/guide). A test runs them and compares what they log with what this guide says.
