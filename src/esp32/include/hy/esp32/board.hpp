// The boards a firmware made in the patch can be built for: the ESP32-WROOM-32 module (the `esp32`
// node), the ESP32-S3-WROOM-1 module (`esp32s3`), the WeAct Black Pill, STM32F411CE (`blackpill`)
// and the Raspberry Pi Pico 2, RP2350 (`pico2`). What each pin can do and where its pad is (for
// the firmware designer's picture). Qt-free.
//
// A pin is an int: the ESP32's and the RP2350's GPIO number; on an STM32 16 × port + bit (PA0 0,
// PB0 16, PC13 45).
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace hy::esp32 {

/// What a pin does in a firmware. The numbers are not on the wire.
enum class Mode : std::uint8_t {
    Off,
    In,    // digital input, reported on change (debounced)
    Out,   // digital output
    Adc,   // analog input, reported at a rate
    Pwm,   // LEDC PWM output, duty 0..1
    Dac,   // 8-bit DAC output, 0..1
    Touch, // capacitive touch, raw reading at a rate
    Servo, // 50 Hz servo pulse, angle in degrees
};

std::string_view mode_name(Mode m) noexcept;
std::optional<Mode> parse_mode(std::string_view s) noexcept;
/// Whether the patch writes to the pin (an inlet) rather than reads it (an outlet).
bool is_output(Mode m) noexcept;

struct PinCaps
{
    int gpio = -1;
    bool input = false;  // digital input
    bool output = false; // digital output (and PWM, servo)
    bool pull = false;   // internal pull-up/down
    int adc = 0;         // 0: none, 1: ADC1, 2: ADC2 (unusable with Wi-Fi; the firmware has none)
    bool dac = false;
    int touch = -1;         // touch channel T0..T9, -1: none
    bool strapping = false; // sampled at reset: a level forced on it can stop the boot
    std::string_view note;  // a word for the designer: "input only", "boot button"…
    // The timer its PWM is on: -1 any (the ESP32's LEDC), 0 none, n: TIMn (STM32: the core's first
    // in its pin map) with the channel; the RP2350: slice n − 1, channel 1 (A) or 2 (B). The
    // channels of one timer share its frequency.
    int timer = -1, channel = 0;
    bool caution = false; // the note is a warning when the pin is used (not a strapping pin)

    bool can(Mode m) const noexcept;
};

/// A pad of the module: a GPIO (gpio >= 0) or a power/control pad (gpio < 0) with a label.
struct HeaderPin
{
    int gpio = -1;
    std::string_view label; // "IO23", "TXD0", "3V3", "GND"…
};

enum class Family : std::uint8_t {
    Esp32, // Arduino-ESP32: the link on UART0 through the board's USB serial chip
    Stm32, // STM32duino: the link on the chip's own USB (CDC)
    Rp2,   // Arduino-Pico (earlephilhower): the link on the chip's own USB (CDC)
};

/// An I2C controller and the pins it can have (STM32, RP2350: fixed by the pin functions; the ESP32
/// routes any pin, it has none of these).
struct I2cPins
{
    int controller; // 1: I2C1…
    std::span<const int> sda, scl;
};

/// A UART and the pins it can have (STM32, RP2350: fixed by the pin functions; the ESP32 routes any
/// pin, it has none of these). The one the link may take is not here.
struct UartPins
{
    int controller; // 1-based: USART1…, the RP2350's UART0 is 1
    std::span<const int> tx, rx;
};

/// One way the link to the engine can go, where a board has more than one (the S3: its own USB or
/// UART0 through the board's USB chip): the pins it takes.
struct Link
{
    std::string_view id;    // "usb", "uart"
    std::string_view title; // for the designer
    std::span<const int> pins;
};

struct Board
{
    std::string_view id;    // the PlatformIO board id: "esp32dev"
    std::string_view title; // "ESP32-WROOM-32"
    std::string_view node;  // the node type that carries it: "esp32"
    Family family = Family::Esp32;
    std::span<const PinCaps> pins;
    std::span<const HeaderPin> left, right; // the module's sides, top to bottom (antenna up)
    std::span<const HeaderPin> bottom;      // its bottom edge, left to right
    std::span<const HeaderPin> onboard;     // wired on the board, on no header (the Pico's LED)
    int sda = 21, scl = 22;                 // the usual I2C pins
    std::span<const int> reserved;          // the link to the engine and the flash
    std::span<const int> link;              // of those, the link (the designer says so)
    int led = 2;                            // the on-board LED
    bool led_low = false;                   // lit when driven low
    int i2c_buses = 2;                      // I2C controllers
    int pio_machines = 0;           // PIO state machines (the RP2350's 12): I2C buses, bridge ADCs
    std::span<const I2cPins> i2c;   // empty: any pins
    int uarts = 2;                  // UARTs for the patch (the ESP32's UART1 and UART2)
    std::span<const UartPins> uart; // empty: any pins
    int pwm_channels = 16;          // ESP32: LEDC channels; STM32: by timers (PinCaps)
    std::span<const std::string_view> uploads; // how it is flashed, the default first; empty: one
    std::span<const Link> links; // the ways of the link, the default first; empty: `link` only
    std::string_view name;       // short, for people: "ESP32", "ESP32-S3", "Black Pill", "Pico 2"
    std::string_view maker;      // the designer's lines on the module: "Espressif · Wi-Fi · BT"
    std::string_view specs;      // "240 MHz · 4 MB flash"
    std::string_view doc;        // the node's
    bool touch_rises = false;    // a touch raises the reading (the S3), not lowers it

    const PinCaps *pin(int gpio) const noexcept;
    /// For people: "GPIO 23", "PA0", "GP25".
    std::string pin_name(int gpio) const;
    /// The PWM timer and channel of a pin for people: "TIM2 CH1", "PWM slice 3 B"; empty: none.
    std::string pwm_name(const PinCaps &caps) const;
    /// The timer alone: "TIM2", "PWM slice 3".
    std::string timer_name(int timer) const;
    /// On headers (a development board drawn as one), not a module with castellated pads.
    bool on_headers() const noexcept { return family != Family::Esp32; }
    /// In the generated C++: "23", "PA0".
    std::string code_pin(int gpio) const;
    /// In a port's default name: "23", "pa0".
    std::string port_pin(int gpio) const;
    /// The I2C controller of an SDA/SCL pair: 0 when the pair is not one (the ESP32: always 1).
    int i2c_controller(int sda, int scl) const noexcept;
    /// A controller (1-based, as i2c_controller gives it) for people: the STM32's "I2C1"…, the
    /// ESP32's and the RP2350's "I2C0", "I2C1" (they count from 0); "PIO" for pio_i2c (−1).
    std::string i2c_name(int controller) const;
    /// The UART a TX/RX pair is of, 1-based: 0 when the pair is not one (the ESP32: always 1).
    int uart_controller(int tx, int rx) const noexcept;
    /// A UART (1-based) for people: "USART1", the ESP32's "UART1", the RP2350's "UART0".
    std::string uart_name(int controller) const;
};

/// The boards there are: the ESP32-WROOM-32 module (PlatformIO's generic `esp32dev`), whatever
/// board carries it; the ESP32-S3-WROOM-1 (`esp32-s3-devkitc-1`); the WeAct Black Pill with an
/// STM32F411CE (`blackpill_f411ce`); the Raspberry Pi Pico 2 (`rpipico2`).
std::span<const Board> boards() noexcept;
const Board *board(std::string_view id) noexcept;
const Board &default_board() noexcept;
/// The board a node type is built for by default ("esp32", "blackpill", "pico2"); null for another
/// type.
const Board *board_of_node(std::string_view node) noexcept;
/// Whether a node type is one of these (its firmware is made in the designer).
bool is_firmware_node(std::string_view node) noexcept;

} // namespace hy::esp32
