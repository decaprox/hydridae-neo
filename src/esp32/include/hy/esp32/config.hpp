// The firmware of an `esp32`, `esp32s3`, `blackpill` or `pico2` node: the board, what each pin does
// and the buses with their sensors. It lives in the patch as JSON (the node's hidden `code`
// attribute) and decides both the firmware that is built and the node's ports. Qt-free. (On an
// STM32 a pin is 16 × port + bit: board.hpp; "upload" is how it is flashed, "dfu" or "stlink",
// "picotool" or "cmsis-dap", absent: the board's first.)
//
// {"board":"esp32dev","baud":921600,"failsafe":2000,
//  "pins":[{"gpio":2,"mode":"out","name":"led"},
//          {"gpio":34,"mode":"adc","name":"pot","rate":50,"units":"norm"}],
//  "buses":[{"kind":"i2c","name":"i2c","sda":21,"scl":22,"freq":400000,
//            "devices":[{"type":"bh1750","name":"light","addr":35,"rate":2}]},
//           {"kind":"i2c","name":"pio","sda":10,"scl":11,"freq":100000,"pio":true,
//            "devices":[]},  (an RP2350's bus on a PIO state machine)
//           {"kind":"stepper","name":"x","step":25,"dir":26,"en":27,"home":34,
//            "home_pull":"none","home_low":true,"speed":1000,"accel":2000,"rate":20},
//           {"kind":"hx711","name":"pressure","chip":"tm7711","dout":32,"sck":33,"pulses":25,
//            "rate":10,"offset":-180000,"scale":0.0001,"unit":"kPa"},
//           {"kind":"uart","name":"uart1","tx":25,"rx":26,
//            "devices":[{"type":"mhz19b","name":"air","rate":0.2,"range":5000,"abc":true}]}]}
#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "hy/esp32/board.hpp"

namespace hy::esp32 {

enum class Pull : std::uint8_t { None, Up, Down };
/// How an analog input reaches the patch: 0..1, the raw 12-bit count, or volts (calibrated).
enum class Units : std::uint8_t { Norm, Raw, Volts };

struct PinConfig
{
    int gpio = -1;
    Mode mode = Mode::Off;
    std::string name; // the port name; empty: "<mode><gpio>"
    Pull pull = Pull::None;
    bool invert = false;        // in, out
    int debounce_ms = 5;        // in
    double rate_hz = 50;        // adc, touch
    Units units = Units::Norm;  // adc
    int pwm_freq = 5000;        // pwm
    int pwm_bits = 10;          // pwm
    double initial = 0;         // outputs: the value at boot (out 0/1, pwm/dac 0..1, servo degrees)
    std::optional<double> safe; // outputs: the value on failsafe; none: `initial`
    friend bool operator==(const PinConfig &, const PinConfig &) = default;
};

struct DeviceConfig
{
    std::string type; // a SensorType id (on an I2C bus) or a UartSensorType's (on a UART)
    std::string name; // the prefix of its ports; empty: the type
    int addr = -1;    // -1: the type's default
    double rate_hz = 2;
    // mhz19b
    int range = 5000; // the detection range, ppm: 2000, 5000 or 10000
    bool abc = true;  // automatic baseline correction: the lowest of each 24 h is 400 ppm
    friend bool operator==(const DeviceConfig &, const DeviceConfig &) = default;
};

/// A group of pins working together: an I2C bus with its sensors (kind "i2c"), a stepper
/// motor driver with STEP/DIR inputs (kind "stepper": A4988, DRV8825, TMC2208…), a 24-bit
/// bridge ADC on DOUT and SCK (kind "hx711": HX711, HX710A/B, TM7711: load cells, pressure
/// sensors such as the MPS20N0040D), or a UART with a sensor on it (kind "uart").
struct BusConfig
{
    std::string kind = "i2c";
    std::string name = "i2c";
    // i2c
    int sda = 21, scl = 22;
    int freq = 400000;
    bool pio = false;    // RP2350: on a PIO state machine, any two pins with SCL = SDA + 1
    int controller = -1; // ESP32: its I2C controller, 0 (Wire) or 1 (Wire1); -1: the next free
                         // one in config order. (An STM32's and an RP2350's come from its pins.)
    std::vector<DeviceConfig> devices; // of an I2C bus; of a UART: one at most
    // stepper
    int step = -1, dir = -1;
    int en = -1;               // the driver's ENABLE, -1: none (wired to enabled)
    int home = -1;             // a home (end) switch, -1: none
    Pull home_pull = Pull::Up; // a switch to GND with the pull-up
    bool home_low = true;      // the switch closed reads low
    bool dir_invert = false;   // the motor turns the other way
    bool en_high = false;      // ENABLE is active high (most drivers: low)
    double max_speed = 1000;   // steps/s, at boot (the `speed` inlet changes it)
    double accel = 2000;       // steps/s²; 0: none (full speed at once)
    double rate_hz = 20;       // position reports while it moves
    bool enabled = true;       // at boot
    // hx711 (rate_hz: values a second, the chip's rate at most; each the mean of the chip's
    // readings since the last: every one is read)
    int dout = -1, sck = -1;
    std::string chip = "hx711"; // a BridgeChip id
    int pulses = 25;            // SCK pulses a reading: 25, 26, 27 (the next input: BridgeChip)
    double offset = 0;          // the value is (count − offset) × scale
    double scale = 1;
    std::string unit; // what the value is in, for people ("kPa", "g"); empty: counts
    // uart (its speed is the sensor's: UartSensorType::baud)
    int tx = -1, rx = -1; // the board's pins: TX to the sensor's RX, RX to its TX
    friend bool operator==(const BusConfig &, const BusConfig &) = default;
};

/// The fastest a stepper can be driven (the firmware's step tick is 50 µs).
inline constexpr double max_step_rate = 10000;

struct Config
{
    std::string board = "esp32dev";
    std::uint32_t baud = 921600;
    /// The board's failsafe: no frame from the engine for this long (it pings every 0.5 s) and
    /// the outputs go to their safe values, the steppers stop and their drivers are switched off.
    /// 0: off.
    std::uint32_t failsafe_ms = 2000;
    std::string upload; // how it is flashed (Board::uploads); empty: the board's default
    std::string link;   // which way the link goes (Board::links); empty: the board's default
    std::vector<PinConfig> pins;
    std::vector<BusConfig> buses;
    friend bool operator==(const Config &, const Config &) = default;
};

/// An I2C sensor the firmware knows how to read.
struct SensorType
{
    std::string_view id, title;
    int addr;                                 // default address
    std::span<const int> addrs;               // the ones it can have
    std::span<const std::string_view> fields; // one outlet each: "lux", "temperature"…
    std::span<const std::string_view> units;  // per field: "lx", "°C"…
};
std::span<const SensorType> sensor_types() noexcept;
const SensorType *sensor_type(std::string_view id) noexcept;

inline constexpr std::string_view flag_unit = "0/1";

/// A sensor on a UART the firmware knows how to read.
struct UartSensorType
{
    std::string_view id, title;
    int baud;                                       // 8N1
    double rate_hz, max_hz;                         // readings a second: the usual, the most
    std::span<const std::string_view> fields;       // one outlet each: "co2"…
    std::span<const std::string_view> units;        // per field; flag_unit: it is 0 or 1
    std::span<const std::string_view> field_docs;   // per field, empty: nothing to add
    std::span<const std::string_view> commands;     // one inlet each, any value: "calibrate"
    std::span<const std::string_view> command_docs; // per command
};
std::span<const UartSensorType> uart_sensor_types() noexcept;
const UartSensorType *uart_sensor_type(std::string_view id) noexcept;

/// A 24-bit bridge ADC of the HX711 kind: one data line clocked out by SCK; the pulses after the
/// 24 bits pick what the next reading is of.
struct BridgeChip
{
    std::string_view id, title;
    std::array<std::string_view, 3> inputs; // after 25, 26, 27 pulses
    double max_hz;                          // its fastest data rate
};
std::span<const BridgeChip> bridge_chips() noexcept;
const BridgeChip *bridge_chip(std::string_view id) noexcept;

/// The pins a bus takes (-1s left out).
std::vector<int> bus_pins(const BusConfig &b);

/// A new firmware for a board (Board::id): the on-board LED as an output.
Config default_config(std::string_view board = "esp32dev");
std::expected<Config, std::string> parse_config(std::string_view json);
/// Canonical compact JSON (the same config gives the same text: it is hashed).
std::string to_json(const Config &c);

/// What is wrong with it: unknown board, a pin twice, a mode the pin cannot do, a reserved pin, an
/// unknown sensor, two sensors at one address. Empty: it can be built.
std::vector<std::string> problems(const Config &c);
/// Softer remarks: strapping pins, ADC2 pins.
std::vector<std::string> warnings(const Config &c);

/// The ports of a stepper bus.
enum class StepperPort : std::uint8_t {
    None,
    Target,   // inlet: the position to go to, steps
    Speed,    // inlet: the top speed, steps/s
    Enable,   // inlet: 0/1 (only with an EN pin)
    Zero,     // inlet: any value: the position here becomes 0 (and the target)
    Position, // outlet: steps
    Home,     // outlet: 0/1, the home switch (only with a HOME pin)
};

/// The ports of a bridge ADC (hx711).
enum class BridgePort : std::uint8_t {
    None,
    Value, // outlet: (count − offset) × scale, each reading
    Tare,  // inlet: any value: the next reading becomes 0
};

/// One value on the wire between the engine and the board; also one port of the node.
struct Channel
{
    std::uint8_t id = 0;                   // the number on the wire
    bool output = false;                   // engine -> board (an inlet)
    std::string name;                      // the port name
    Mode mode = Mode::Off;                 // of a pin; Off for a sensor field
    int pin = -1;                          // index into Config::pins, or -1
    int bus = -1, device = -1, field = -1; // a sensor field (bus also for a stepper)
    StepperPort stepper = StepperPort::None;
    BridgePort bridge = BridgePort::None;
    int command = -1; // of a UART sensor (UartSensorType::commands): an inlet, any value
};
/// Every channel in wire order: the pins in config order, then the buses in config order (an
/// I2C bus: each sensor's fields; a stepper: target, speed, enable, zero, position, home; a
/// bridge ADC: value, tare; a UART: its sensor's fields, then its commands).
std::vector<Channel> channels(const Config &c);
/// A UART sensor's field that is 0 or 1 (`ready` of the MH-Z19B): an int, as a digital input's.
bool is_flag(const Config &c, const Channel &ch);
/// The name a pin's port gets (unnamed: "<mode><pin>": "out2", "adc_pa0").
std::string port_name(const Config &c, const PinConfig &p);
/// The controller of an I2C bus on a PIO state machine (BusConfig::pio), not a hardware one.
inline constexpr int pio_i2c = -1;
/// PIO state machines the config leaves free (the board's, less the PIO I2C buses and the bridge
/// ADCs); 0 on a board without PIO.
int pio_machines_left(const Config &c);
/// An I2C controller (1-based; pio_i2c: two pins in a row, SDA then SCL): the SDA and SCL pins a
/// bus on it gets, free of the config's other pins and buses (`except_bus`: the bus being moved,
/// its own pins count as free); the board's usual pair first (an STM32: the controller's pins; an
/// ESP32: any two). None: the board has no such controller or no pins are free.
std::optional<std::pair<int, int>> i2c_pins_for(const Config &c, int controller,
                                                int except_bus = -1);
/// The controller each I2C bus is on, 1-based (0 for another bus, or an STM32 pair of no
/// controller; pio_i2c for a bus on the PIO): an STM32's from its pins; an ESP32's its
/// `controller`, or the first one no bus before it has (and none names).
std::vector<int> i2c_controllers(const Config &c);
int i2c_controller_of(const Config &c, std::size_t bus);

/// The UART each uart bus is on, 1-based (0: another bus, a pair of no UART, or none left): an
/// STM32's and an RP2350's from its pins, an ESP32's the next in config order.
std::vector<int> uart_controllers(const Config &c);
/// Free TX and RX pins on a UART no bus is on yet. None: no UART or no pins are free.
std::optional<std::pair<int, int>> uart_pins_for(const Config &c);

/// Which way the link goes ("usb", "uart"; "" for a board with one way).
std::string link_of(const Config &c);
/// The pins the link takes (with the board's way of it): not for the patch.
std::span<const int> link_pins(const Config &c);

/// How a board is flashed: the config's choice or the board's default ("" for the ESP32).
std::string upload_of(const Config &c);

/// FNV-1a of the canonical JSON and the protocol version: the board reports the hash of its
/// firmware, the node compares it with its own config. A UART sensor's port names are in it too.
std::uint32_t config_hash(const Config &c);

/// Engine values <-> raw wire values of a channel.
std::uint32_t to_wire(const Config &c, const Channel &ch, double v);
double from_wire(const Config &c, const Channel &ch, std::uint32_t raw);

} // namespace hy::esp32
