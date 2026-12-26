# DreamSourceLab DSLogic Plus (a logic analyser)

The node: `sigrok.capture @driver dreamsourcelab-dslogic` (`src/io_sigrok`, needs `sigrok-cli`).

## Preparation
1. `sigrok-cli` (Debian/Ubuntu: the package `sigrok-cli`).
2. DreamSourceLab's firmware and FPGA bitstreams are not part of sigrok. They are extracted from DSView by the script
   `sigrok-fwextract-dreamsourcelab-dslogic` (the repository sigrok-util) and put into
   `/usr/share/sigrok-firmware/` (or `~/.local/share/sigrok-firmware/`). The files needed are
   `dreamsourcelab-dslogic-plus-fx2.fw` and `dreamsourcelab-dslogic-plus-fpga.fw`.
3. Access to USB without root: the udev rule of the package `libsigrok` (`60-libsigrok.rules`), the user
   in the group `plugdev`.
4. Check: `sigrok-cli --scan` must show `dreamsourcelab-dslogic - DreamSourceLab DSLogic Plus …`.

## Example
```
sigrok.capture @driver dreamsourcelab-dslogic @channels D0,D1 @samplerate 10m @samples 100000
               @trigger D0=f @config voltage_threshold=1.6-1.6 @decoder i2c:scl=D0:sda=D1
```
Outlet 0 is the capture (`Digital`, 2 bytes per sample for 16 channels) → the node `logic`;
outlet 1 is the decoder's lines → `table`/`textlog`.

Without the instrument the same works with `@driver demo` (`examples/logic.hyp`).
