#include "hy/esp32/board.hpp"

#include <algorithm>
#include <array>

namespace hy::esp32 {

namespace {

constexpr std::array<std::pair<Mode, std::string_view>, 8> mode_names{{
    {Mode::Off, "off"},
    {Mode::In, "in"},
    {Mode::Out, "out"},
    {Mode::Adc, "adc"},
    {Mode::Pwm, "pwm"},
    {Mode::Dac, "dac"},
    {Mode::Touch, "touch"},
    {Mode::Servo, "servo"},
}};

// ESP32 (WROOM-32) GPIOs: ESP32 datasheet §2.2 and the IO_MUX table. GPIO 1/3 carry the link to
// the engine (UART0), 6–11 the SPI flash: neither is offered.
constexpr PinCaps P(int gpio, bool out, bool pull, int adc, bool dac, int touch, bool strap,
                    std::string_view note)
{
    return PinCaps{gpio, true, out, pull, adc, dac, touch, strap, note};
}

constexpr std::array<PinCaps, 24> esp32_pins{{
    P(0, true, true, 2, false, 1, true, "boot button: must be high at reset"),
    P(2, true, true, 2, false, 2, true, "low at reset to flash (the LED of many boards)"),
    P(4, true, true, 2, false, 0, false, ""),
    P(5, true, true, 0, false, -1, true, "high at reset (SDIO timing)"),
    P(12, true, true, 2, false, 5, true, "flash voltage: keep low at reset"),
    P(13, true, true, 2, false, 4, false, ""),
    P(14, true, true, 2, false, 6, false, ""),
    P(15, true, true, 2, false, 3, true, "high at reset (boot log)"),
    P(16, true, true, 0, false, -1, false, "PSRAM on WROVER modules"),
    P(17, true, true, 0, false, -1, false, "PSRAM on WROVER modules"),
    P(18, true, true, 0, false, -1, false, ""),
    P(19, true, true, 0, false, -1, false, ""),
    P(21, true, true, 0, false, -1, false, "I2C SDA by default"),
    P(22, true, true, 0, false, -1, false, "I2C SCL by default"),
    P(23, true, true, 0, false, -1, false, ""),
    P(25, true, true, 2, true, -1, false, "DAC1"),
    P(26, true, true, 2, true, -1, false, "DAC2"),
    P(27, true, true, 2, false, 7, false, ""),
    P(32, true, true, 1, false, 9, false, ""),
    P(33, true, true, 1, false, 8, false, ""),
    P(34, false, false, 1, false, -1, false, "input only, no pull"),
    P(35, false, false, 1, false, -1, false, "input only, no pull"),
    P(36, false, false, 1, false, -1, false, "VP: input only, no pull"),
    P(39, false, false, 1, false, -1, false, "VN: input only, no pull"),
}};

// The ESP32-WROOM-32 module itself (datasheet §3, pin layout): 38 castellated pads, antenna at the
// top; pads 1–14 down the left side, 15–24 along the bottom, 25–38 up the right side. Any board
// built on the module (a DevKit, one's own PCB) has these.
constexpr std::array<HeaderPin, 14> module_left{{
    {-1, "GND"},
    {-1, "3V3"},
    {-1, "EN"},
    {36, "VP"},
    {39, "VN"},
    {34, "IO34"},
    {35, "IO35"},
    {32, "IO32"},
    {33, "IO33"},
    {25, "IO25"},
    {26, "IO26"},
    {27, "IO27"},
    {14, "IO14"},
    {12, "IO12"},
}};
constexpr std::array<HeaderPin, 10> module_bottom{{
    {-1, "GND"},
    {13, "IO13"},
    {9, "SD2"},
    {10, "SD3"},
    {11, "CMD"},
    {6, "CLK"},
    {7, "SD0"},
    {8, "SD1"},
    {15, "IO15"},
    {2, "IO2"},
}};
constexpr std::array<HeaderPin, 14> module_right{{
    {-1, "GND"},
    {23, "IO23"},
    {22, "IO22"},
    {1, "TXD0"},
    {3, "RXD0"},
    {21, "IO21"},
    {-1, "NC"},
    {19, "IO19"},
    {18, "IO18"},
    {5, "IO5"},
    {17, "IO17"},
    {16, "IO16"},
    {4, "IO4"},
    {0, "IO0"},
}};
constexpr std::array<int, 8> esp32_reserved{1, 3, 6, 7, 8, 9, 10, 11};

const std::array<Board, 1> all_boards{{
    Board{"esp32dev", "ESP32-WROOM-32", esp32_pins, module_left, module_right, module_bottom, 21,
          22, esp32_reserved},
}};

} // namespace

std::string_view mode_name(Mode m) noexcept
{
    for (const auto &[mode, name] : mode_names)
        if (mode == m)
            return name;
    return "off";
}

std::optional<Mode> parse_mode(std::string_view s) noexcept
{
    for (const auto &[mode, name] : mode_names)
        if (name == s)
            return mode;
    return std::nullopt;
}

bool is_output(Mode m) noexcept
{
    return m == Mode::Out || m == Mode::Pwm || m == Mode::Dac || m == Mode::Servo;
}

bool PinCaps::can(Mode m) const noexcept
{
    switch (m) {
    case Mode::Off:
        return true;
    case Mode::In:
        return input;
    case Mode::Out:
    case Mode::Pwm:
    case Mode::Servo:
        return output;
    case Mode::Adc:
        return adc != 0;
    case Mode::Dac:
        return dac;
    case Mode::Touch:
        return touch >= 0;
    }
    return false;
}

const PinCaps *Board::pin(int gpio) const noexcept
{
    const auto it = std::ranges::find(pins, gpio, &PinCaps::gpio);
    return it == pins.end() ? nullptr : &*it;
}

std::span<const Board> boards() noexcept
{
    return all_boards;
}

const Board *board(std::string_view id) noexcept
{
    const auto it = std::ranges::find(all_boards, id, &Board::id);
    return it == all_boards.end() ? nullptr : &*it;
}

const Board &default_board() noexcept
{
    return all_boards.front();
}

} // namespace hy::esp32
