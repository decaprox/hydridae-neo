# OWON OW18B (a BLE multimeter)

The node: `ow18b` (`src/io_ble`). It should also work with OW18E, B35T+, B41T+ (the same format).

## Connecting
- Turn on Bluetooth on the multimeter (the button with the BT symbol). The instrument advertises itself as `BDM`.
- Without attributes the node looks for the first device named `BDM*` for 15 seconds, connects and
  reconnects after a break. For several instruments: `ow18b @address AA:BB:CC:DD:EE:FF`
  (the address is seen with `ble.scan`).
- Pairing is not needed. If BlueZ holds the instrument since a previous session:
  `bluetoothctl disconnect <address>`.

## The protocol (reverse-engineered by the community)
Notifications on the characteristic `0000fff4-0000-1000-8000-00805f9b34fb`, 6 bytes = three LE words:

| Word | Bits | Meaning |
|---|---|---|
| 0 | 0..2 | the number of decimals |
| 0 | 3..5 | the scale: 1 n, 2 µ, 3 m, 4 —, 5 k, 6 M |
| 0 | 6..9 | the function: 0 V DC, 1 V AC, 2 A DC, 3 A AC, 4 Ω, 5 F, 6 Hz, 7 %, 8 °C, 9 °F, 10 diode, 11 continuity, 12 hFE, 13 NCV |
| 1 | — | flags (HOLD/REL/AUTO/…): **not decoded**, given as `flags` |
| 2 | 15 | sign |
| 2 | 0..14 | value; `0x7fff` — open/overload (OL) |

Sources: [sercona/Owon-Multimeters](https://github.com/sercona/Owon-Multimeters) (`code/decode_only.c`,
the reference packet `22 f1 04 00 9f 11` = 45.11 Ω), [rbelnienk/OWON-OW18B-BLE-Connector](https://github.com/rbelnienk/OWON-OW18B-BLE-Connector).

## What to check on a real instrument
- That values and units match in all modes (especially Hz, °C, capacitance).
- The layout of the flags: turn on HOLD, REL, the manual range and write down `flags` from the outlet `info`.
