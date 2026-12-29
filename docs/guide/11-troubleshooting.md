# When it does not work

## Nothing comes out of a node

1. Connect a `print` to the outlet of the node **before** it. Does anything arrive?
2. Did the value come to a cold inlet? Those only remember. See [Hot and cold inlets](02-how-a-patch-thinks.md#hot-and-cold-inlets).
3. Is a `metro` or a generator running? Without `@autostart` it waits for a start.
4. Is there an error on the node? Select it and read the inspector.

## The result is one step old

One value goes to two inlets, and the hot one gets it first. Put a `trigger` in between. See [Order](02-how-a-patch-thinks.md#order-the-trigger).

## The knob does not turn

The patch is unlocked, so a drag moves the box. Press `Ctrl+E`.

## `unknown node type`

- The name has a mistake: look for it with `Ctrl+F`.
- The node is in a library the engine does not know: add its folder in **Settings → Engine** or with `--lib`.
- This build lacks it. When CMake does not find a library, it leaves out the nodes that need it and says so. `hyd list-nodes` shows what there is.

## `cascade aborted … feedback loop?`

A loop of wires without a `delay` in it. See [Loops](02-how-a-patch-thinks.md#loops).

## The editor does not connect

- "Nothing listens on this port": is `hyd serve` running, and on this address? By default it listens only to `127.0.0.1`, that is, to its own computer. See [In the laboratory](10-laboratory.md#connect-from-another-computer).
- "Refused": the token is missing or wrong.

## The serial port does not open

- `Permission denied`: your user must be in the group `dialout`. Log out and in after this:

  ```bash
  sudo usermod -aG dialout $USER
  ```

- The port has another name: `serial.ports` lists them. A name that does not change is in `/dev/serial/by-id/`.
- Another program holds it, often a serial monitor.
- The port belongs to the computer **with the engine**, not to the one with the editor.

## The board does not answer

- `the board runs another firmware: flash it`: you changed something in the designer. Press **Flash**.
- `silent: no answer for 2 s`: check the cable. Some USB cables only charge.
- Flashing does not start: hold the button BOOT on the board while it connects.

## The file is not where I looked

Files of a patch, `csv.write` and `image.save` too, are on the computer with the engine. A name without a folder is in the folder where the engine was started; for the service it is `/var/lib/hydridae`.

## The patch is slow or jerky

- `hyd run patch.hyp --duration 10 --stats` shows how late the timers are.
- A slow `py` node holds up everything: add `@async`.
- Work on a smaller picture: `@width 640` on `camera`, or `cv.resize`.
- Send blocks and not single numbers: `@block` on the generators, `collect` for your own data.

## What was tried on real hardware

The program is young. Everything is tested with simulated devices; this is what is known about real ones.

| | State |
|---|---|
| `esp32` (ESP32-WROOM-32 DevKit) | tried on a board with a bridge pressure sensor (TM7711); the other modes and sensors build but are **not all tried** |
| `esp32s3`, `blackpill`, `pico2` | the firmware builds; **not tried** on a board |
| `ow18b` multimeter | **not tried** on the instrument; the decoder is checked on known packets |
| `sigrok.capture` with a DSLogic | **not tried**; works with the demo driver |
| HydridaeLink over Wi-Fi | **not tried** |
| Raspberry Pi | the engine has a package; the tests do not run there yet |

If you tried something, please tell: open an issue with the name of the device and what happened. For a problem, add the patch, the log and the output of `hyd --version`.
