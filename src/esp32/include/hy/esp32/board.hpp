// The modules the `esp32` node can be built for: what each GPIO can do and where its pad is (for
// the firmware designer's picture). Qt-free.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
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

    bool can(Mode m) const noexcept;
};

/// A pad of the module: a GPIO (gpio >= 0) or a power/control pad (gpio < 0) with a label.
struct HeaderPin
{
    int gpio = -1;
    std::string_view label; // "IO23", "TXD0", "3V3", "GND"…
};

struct Board
{
    std::string_view id;    // the PlatformIO board id: "esp32dev"
    std::string_view title; // "ESP32-WROOM-32"
    std::span<const PinCaps> pins;
    std::span<const HeaderPin> left, right; // the module's sides, top to bottom (antenna up)
    std::span<const HeaderPin> bottom;      // its bottom edge, left to right
    int sda = 21, scl = 22;                 // the usual I2C pins
    std::span<const int> reserved;          // the link to the engine (UART0) and the flash

    const PinCaps *pin(int gpio) const noexcept;
};

/// The boards there are: the ESP32-WROOM-32 module (PlatformIO's generic `esp32dev`), whatever
/// board carries it.
std::span<const Board> boards() noexcept;
const Board *board(std::string_view id) noexcept;
const Board &default_board() noexcept;

} // namespace hy::esp32
