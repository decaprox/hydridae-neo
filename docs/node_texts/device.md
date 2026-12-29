# esp32
> An ESP32 board as a box in the patch.
A middle click on the box opens the firmware designer. There you choose what each pin does and which sensors hang on the I2C bus, and one button builds the firmware and puts it on the board. You write no code. Outputs of the board are inlets of the box, inputs and sensors are outlets.

Begin with [Tutorial: an ESP32 board](../05-esp32.md).

arg: port | | the serial port: `/dev/ttyUSB0`. `serial.ports` lists them
tip: A PWM output takes 0 to 1, a servo 0 to 180 degrees, an analog input gives volts, 0 to 1 or the raw count, as you choose.
tip: The outlet `link` is 1 while the board answers.
tip: Pins 34 to 39 are inputs only. The designer does not offer what the chip cannot do.
see: esp32s3, blackpill, pico2, serial, scale

# esp32s3
> An ESP32-S3 board as a box in the patch.
Works like `esp32`: a middle click opens the firmware designer, a button puts the firmware on the board. The S3 has a USB port of its own, so most boards need no USB chip.

arg: port | | the serial port, often `/dev/ttyACM0`
tip: The outlet `link` is 1 while the board answers.
see: esp32, blackpill, pico2, serial.ports

# blackpill
> A Black Pill board (STM32F411) as a box in the patch.
Works like `esp32`: a middle click opens the firmware designer. To put the firmware on the board over USB, hold BOOT0 while you press reset, or use an ST-Link.

arg: port | | the serial port, often `/dev/ttyACM0`
tip: The outlet `link` is 1 while the board answers.
see: esp32, pico2, esp32s3, serial.ports

# pico2
> A Raspberry Pi Pico 2 as a box in the patch.
Works like `esp32`: a middle click opens the firmware designer. The Pico 2 also reads bridge converters for load cells with its PIO.

arg: port | | the serial port, often `/dev/ttyACM0`
tip: The outlet `link` is 1 while the board answers.
see: esp32, blackpill, esp32s3, serial.ports

# serial
> Talks to anything on a serial port: an Arduino, a balance, a pump.
Lines of text come out as they arrive. What you send goes out with the end of line added. If the cable is pulled out, the port opens again when it is back.

arg: path | | the port: `/dev/ttyUSB0`
arg: baud | 115200 | the speed; it has to be the one of the device
attr: framing | line | `line` text line by line; `slip` and `cobs` binary frames; `raw` bytes as they come
attr: eol | \r\n | what to add at the end of a line you send
msg: text | send a line
msg: bytes, a list of numbers 0 to 255 | send bytes
tip: "Permission denied"? Your user has to be in the group `dialout`: [Troubleshooting](../11-troubleshooting.md).
tip: Strange signs come from a wrong baud rate.
tip: A line is one text. Split it with a small `py`, as in the example, then `route`.
see: serial.ports, unpack.bin, route, esp32

# serial.ports
> Lists the serial ports of this computer.
Unplug the device, look, plug it in, look again: the new one is yours.

see: serial, esp32, scpi

# scpi
> Talks to laboratory instruments: supplies, multimeters, oscilloscopes.
Send the commands from the manual as text. A command with `?` is a question, and its answer comes out as a number, a list of numbers or text. The right outlet says which question it answers.

The tutorial is [Sweep a voltage](../04-sweep.md).

arg: address | | `tcp:192.168.1.50` for the network (port 5025 if you give none), `usbtmc:/dev/usbtmc0` for USB
attr: timeout | 2000 | milliseconds to wait for an answer
msg: a command | `OUTP ON`, `VOLT 5`
msg: a question | `MEAS:VOLT?`, `*IDN?`
tip: Try `*IDN?` first: the name of the instrument appears under the box.
tip: Commands keep their order. A question waits until the one before it is answered.
tip: A number in a command: `pack VOLT 0`.
see: pack, metro, route, modbus

# modbus
> Reads and writes registers: industrial sensors, controllers, power meters.
Over the network or over RS-485. The address of a value and its type are in the manual of the device.

arg: address | | `tcp:192.168.1.60` or `rtu:/dev/ttyUSB0:9600`
arg: unit | 1 | the number of the device on the bus
attr: timeout | 1000 | milliseconds to wait for an answer
msg: read holding address [count] [type] | read registers; the type is `u16`, `i16`, `u32`, `i32` or `f32`
msg: read input address [count] [type] | the same from the input registers
msg: read coils address [count], read discrete address [count] | read switches
msg: write address value … | write registers
msg: coil address 0/1 | switch a coil
tip: Manuals count from 1 or from 40001, Modbus from 0. If the values look shifted, take one off the address.
tip: 32-bit values are read with the high word first.
see: scpi, metro, scale, serial

# gpio.in
> Reads a pin of a Raspberry Pi or another small computer.
Gives the level once at the start and then at every change. There is no need to ask.

arg: gpiochipN | | the chip: `gpiochip0`
arg: line | | the number of the pin or its name
attr: bias | | `pull-up`, `pull-down` or `disabled`: what holds the pin when nothing is connected
attr: debounce | 0 | milliseconds in which a jumping contact is ignored
tip: A button to ground wants `@bias pull-up @debounce 5`. It then reads false when pressed.
tip: `gpio.lines` shows which pins there are and which are taken.
see: gpio.out, gpio.lines, toggle, change

# gpio.out
> Switches a pin of a Raspberry Pi or another small computer.
True or any number but 0 switches it on.

arg: gpiochipN | | the chip: `gpiochip0`
arg: line | | the number of the pin or its name
arg: initial | 0 | the level at the start
tip: **The pin is driven as soon as the box exists.** Be sure of the number: on a laptop or a desktop computer such lines belong to the mainboard, and nothing there wants to be switched.
tip: A pin gives a few milliamperes. A relay or a motor needs a driver.
see: gpio.in, gpio.lines, toggle

# gpio.lines
> Lists the pins of this computer, and who uses them.
Each one is a dict with chip, number, name, and the program that holds it. It only looks and changes nothing.

see: gpio.in, gpio.out, iter

# ble.scan
> Looks for Bluetooth LE devices around you.
After the time is over comes a list with the address, the name and the strength of each. The stronger (closer to 0), the nearer.

arg: seconds | 5 | how long to look
see: ow18b, iter, table

# ow18b
> An OWON multimeter over Bluetooth.
For the OW18B, OW18E, B35T+ and B41T+. The reading comes as the display shows it, but always in the base unit: volts, amperes, ohms. If the meter is switched off, the box waits and connects again.

attr: address | the first one found | the address of the meter, when there are several
attr: name | BDM | how its name begins
attr: autoconnect | 1 | 0 connects only when told to
tip: The middle outlet is a dict with the mode and with `overload`. Check it before you believe a number.
tip: Switch Bluetooth on at the meter: usually a long press on a key.
see: ble.scan, display, chart, get

# sigrok.capture
> Records digital signals with a logic analyzer.
Works with any analyzer that sigrok knows, through the program `sigrok-cli`. A bang records and sends the capture to `logic`. A decoder reads I2C, SPI, UART and many others.

attr: driver | demo | the analyzer: `fx2lafw` for the cheap ones, `dreamsourcelab-dslogic` for a DSLogic; `demo` needs no hardware
attr: channels | all | `D0,D1,D2`
attr: samplerate | 1m | samples a second: `100k`, `1m`, `24m`
attr: samples | 10000 | how many to take
attr: trigger | | wait for an edge or a level: `D0=r` rising, `f` falling, `1` high, `0` low
attr: decoder | | `i2c:scl=D0:sda=D1`, `uart:rx=D0:baudrate=9600`
attr: annotations | all | which lines of the decoder to show
attr: config | | settings of the driver: `key=value:key=value`
attr: timeout | 30 | seconds to wait for the trigger
tip: Sample at least four times as fast as the signal; ten times is better.
tip: Try everything with `@driver demo` first.
see: logic, sigrok.scan, textlog

# sigrok.scan
> Lists the logic analyzers that are connected.
see: sigrok.capture, logic
