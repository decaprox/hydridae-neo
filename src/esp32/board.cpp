#include "hy/esp32/board.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>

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

constexpr std::array<int, 2> esp32_link{1, 3};

// ESP32-S3 (WROOM-1): ESP32-S3 datasheet §2 (pins, strapping, ADC, touch) and the WROOM-1
// datasheet's pin layout. GPIO 26–32 carry the flash and are not on the module's pads; 35–37 the
// octal PSRAM of the …R8 modules. The link: GPIO 19/20 (USB) or 43/44 (UART0), as chosen.
constexpr PinCaps S3(int gpio, int adc, int touch, bool strap, std::string_view note,
                     bool caution = false)
{
    PinCaps c{gpio, true, true, true, adc, false, touch, strap, note};
    c.caution = caution;
    return c;
}

constexpr std::array<PinCaps, 36> s3_pins{{
    S3(0, 0, -1, true, "boot button: must be high at reset"),
    S3(1, 1, 1, false, ""),
    S3(2, 1, 2, false, ""),
    S3(3, 1, 3, true, "JTAG source: sampled at reset (leave it floating)"),
    S3(4, 1, 4, false, ""),
    S3(5, 1, 5, false, ""),
    S3(6, 1, 6, false, ""),
    S3(7, 1, 7, false, ""),
    S3(8, 1, 8, false, "I2C SDA by default"),
    S3(9, 1, 9, false, "I2C SCL by default"),
    S3(10, 1, 10, false, ""),
    S3(11, 2, 11, false, ""),
    S3(12, 2, 12, false, ""),
    S3(13, 2, 13, false, ""),
    S3(14, 2, 14, false, ""),
    S3(15, 2, -1, false, "32 kHz crystal (XTAL_32K_P) if one is fitted"),
    S3(16, 2, -1, false, "32 kHz crystal (XTAL_32K_N) if one is fitted"),
    S3(17, 2, -1, false, ""),
    S3(18, 2, -1, false, ""),
    S3(19, 2, -1, false, "USB D−"),
    S3(20, 2, -1, false, "USB D+"),
    S3(21, 0, -1, false, ""),
    S3(35, 0, -1, false, "used by the octal PSRAM of N8R8/N16R8 modules", true),
    S3(36, 0, -1, false, "used by the octal PSRAM of N8R8/N16R8 modules", true),
    S3(37, 0, -1, false, "used by the octal PSRAM of N8R8/N16R8 modules", true),
    S3(38, 0, -1, false, "the RGB LED of a DevKitC-1 v1.1"),
    S3(39, 0, -1, false, "JTAG MTCK"),
    S3(40, 0, -1, false, "JTAG MTDO"),
    S3(41, 0, -1, false, "JTAG MTDI"),
    S3(42, 0, -1, false, "JTAG MTMS"),
    S3(43, 0, -1, false, "UART0 TX"),
    S3(44, 0, -1, false, "UART0 RX"),
    S3(45, 0, -1, true, "flash voltage: keep low at reset"),
    S3(46, 0, -1, true, "boot mode, ROM log: keep low at reset"),
    S3(47, 0, -1, false, ""),
    S3(48, 0, -1, false, "the RGB LED of a DevKitC-1 v1.0 (WS2812)"),
}};

// The ESP32-S3-WROOM-1: 41 pads, antenna at the top; 1–14 down the left side, 15–26 along the
// bottom, 27–40 up the right side (41: the ground pad under it).
constexpr std::array<HeaderPin, 14> s3_left{{
    {-1, "GND"},
    {-1, "3V3"},
    {-1, "EN"},
    {4, "IO4"},
    {5, "IO5"},
    {6, "IO6"},
    {7, "IO7"},
    {15, "IO15"},
    {16, "IO16"},
    {17, "IO17"},
    {18, "IO18"},
    {8, "IO8"},
    {19, "IO19"},
    {20, "IO20"},
}};
constexpr std::array<HeaderPin, 12> s3_bottom{{
    {3, "IO3"},
    {46, "IO46"},
    {9, "IO9"},
    {10, "IO10"},
    {11, "IO11"},
    {12, "IO12"},
    {13, "IO13"},
    {14, "IO14"},
    {21, "IO21"},
    {47, "IO47"},
    {48, "IO48"},
    {45, "IO45"},
}};
constexpr std::array<HeaderPin, 14> s3_right{{
    {-1, "GND"},
    {1, "IO1"},
    {2, "IO2"},
    {43, "TXD0"},
    {44, "RXD0"},
    {42, "IO42"},
    {41, "IO41"},
    {40, "IO40"},
    {39, "IO39"},
    {38, "IO38"},
    {37, "IO37"},
    {36, "IO36"},
    {35, "IO35"},
    {0, "IO0"},
}};
constexpr std::array<int, 7> s3_reserved{26, 27, 28, 29, 30, 31, 32};
constexpr std::array<int, 2> s3_usb{19, 20};
constexpr std::array<int, 2> s3_uart{43, 44};
const std::array<Link, 2> s3_links{{
    {"usb", "the chip's own USB (GPIO 19/20)", s3_usb},
    {"uart", "UART0 through the board's USB chip (GPIO 43/44)", s3_uart},
}};

// WeAct Black Pill V2/V3 with an STM32F411CEU6 (UFQFPN48): RM0383, the datasheet's alternate
// function table and STM32duino's PinMap_TIM / PinMap_I2C for the F411CE. A pin is 16 × port +
// bit. PA11/PA12 are the USB the link runs on; PA13/PA14 (SWD) are not on the long headers.
constexpr int PA(int n)
{
    return n;
}
constexpr int PB(int n)
{
    return 16 + n;
}
constexpr int PC(int n)
{
    return 32 + n;
}
constexpr PinCaps S(int pin, int adc, int timer, int channel, std::string_view note)
{
    PinCaps c{pin, true, true, true, adc, false, -1, false, note};
    c.timer = timer;
    c.channel = channel;
    return c;
}

// PWM: the timer channels STM32duino uses for each pin (not the complementary outputs of TIM1:
// PA7, PB0, PB1, PB13–PB15 have only those first in its map, and are offered without PWM).
constexpr std::array<PinCaps, 28> blackpill_pins{{
    S(PA(0), 1, 2, 1, "the KEY button (to GND)"),
    S(PA(1), 1, 2, 2, ""),
    S(PA(2), 1, 2, 3, ""),
    S(PA(3), 1, 2, 4, ""),
    S(PA(4), 1, 0, 0, ""),
    S(PA(5), 1, 2, 1, ""),
    S(PA(6), 1, 3, 1, ""),
    S(PA(7), 1, 0, 0, ""),
    S(PA(8), 0, 1, 1, "I2C3 SCL"),
    S(PA(9), 0, 1, 2, "USART1 TX"),
    S(PA(10), 0, 1, 3, "USART1 RX"),
    S(PA(15), 0, 2, 1, ""),
    S(PB(0), 1, 0, 0, ""),
    S(PB(1), 1, 0, 0, ""),
    S(PB(2), 0, 0, 0, "BOOT1"),
    S(PB(3), 0, 2, 2, "I2C2 SDA"),
    S(PB(4), 0, 3, 1, "I2C3 SDA"),
    S(PB(5), 0, 3, 2, ""),
    S(PB(6), 0, 4, 1, "I2C1 SCL by default"),
    S(PB(7), 0, 4, 2, "I2C1 SDA by default"),
    S(PB(8), 0, 4, 3, "I2C1 SCL / I2C3 SDA"),
    S(PB(9), 0, 4, 4, "I2C1 SDA"),
    S(PB(10), 0, 2, 3, "I2C2 SCL"),
    S(PB(12), 0, 0, 0, ""),
    S(PB(13), 0, 0, 0, ""),
    S(PB(14), 0, 0, 0, ""),
    S(PB(15), 0, 0, 0, ""),
    S(PC(13), 0, 0, 0, "the LED (lit low); sinks 3 mA at most"),
}};

// The two 20-pin headers with the USB-C connector up, component side seen; the SWD header at the
// bottom end. (PC14/PC15 carry the 32.768 kHz crystal: not offered.)
constexpr std::array<HeaderPin, 20> pill_left{{
    {-1, "VB"},    {PC(13), "C13"}, {PC(14), "C14"}, {PC(15), "C15"}, {-1, "R"},
    {PA(0), "A0"}, {PA(1), "A1"},   {PA(2), "A2"},   {PA(3), "A3"},   {PA(4), "A4"},
    {PA(5), "A5"}, {PA(6), "A6"},   {PA(7), "A7"},   {PB(0), "B0"},   {PB(1), "B1"},
    {PB(2), "B2"}, {PB(10), "B10"}, {-1, "3V3"},     {-1, "GND"},     {-1, "5V"},
}};
constexpr std::array<HeaderPin, 20> pill_right{{
    {PB(12), "B12"}, {PB(13), "B13"}, {PB(14), "B14"}, {PB(15), "B15"}, {PA(8), "A8"},
    {PA(9), "A9"},   {PA(10), "A10"}, {PA(11), "A11"}, {PA(12), "A12"}, {PA(15), "A15"},
    {PB(3), "B3"},   {PB(4), "B4"},   {PB(5), "B5"},   {PB(6), "B6"},   {PB(7), "B7"},
    {PB(8), "B8"},   {PB(9), "B9"},   {-1, "5V"},      {-1, "GND"},     {-1, "3V3"},
}};
constexpr std::array<HeaderPin, 4> pill_swd{{
    {-1, "3V3"},
    {-1, "DIO"},
    {-1, "CLK"},
    {-1, "GND"},
}};
constexpr std::array<int, 2> blackpill_reserved{PA(11), PA(12)};
constexpr std::array<int, 2> i2c1_sda{PB(7), PB(9)};
constexpr std::array<int, 2> i2c1_scl{PB(6), PB(8)};
constexpr std::array<int, 1> i2c2_sda{PB(3)};
constexpr std::array<int, 1> i2c2_scl{PB(10)};
constexpr std::array<int, 2> i2c3_sda{PB(4), PB(8)};
constexpr std::array<int, 1> i2c3_scl{PA(8)};
const std::array<I2cPins, 3> blackpill_i2c{{
    {1, i2c1_sda, i2c1_scl},
    {2, i2c2_sda, i2c2_scl},
    {3, i2c3_sda, i2c3_scl},
}};
// STM32duino's PinMap_UART_TX / _RX for the F411CE (USART6 is on the USB's pins)
constexpr std::array<int, 3> usart1_tx{PA(9), PB(6), PA(15)};
constexpr std::array<int, 3> usart1_rx{PA(10), PB(7), PB(3)};
constexpr std::array<int, 1> usart2_tx{PA(2)};
constexpr std::array<int, 1> usart2_rx{PA(3)};
const std::array<UartPins, 2> blackpill_uart{{
    {1, usart1_tx, usart1_rx},
    {2, usart2_tx, usart2_rx},
}};
// dfu: the ROM's boot loader over USB (BOOT0 held at reset); stlink: an ST-Link on SWD
constexpr std::array<std::string_view, 2> blackpill_uploads{"dfu", "stlink"};

// Raspberry Pi Pico 2 (RP2350A): the RP2350 datasheet's GPIO function table and the Pico 2
// datasheet's pinout. GPIO 0–22 and 26–28 are on the headers; 23 (the SMPS mode), 24 (VBUS
// sense) and 29 (VSYS / 3) are wired on the board, 25 is the LED. Any pin has a pull-up and a
// pull-down; ADC0–2 on 26–28. PWM: GPIO n is on slice n / 2 mod 8, channel A (even) or B (odd);
// the two channels of a slice share its frequency, and GPIO n and n + 16 are one channel. USB is
// on pins of its own: no GPIO is taken by the link.
constexpr PinCaps GP(int gpio, int adc, std::string_view note)
{
    PinCaps c{gpio, true, true, true, adc, false, -1, false, note};
    c.timer = (gpio / 2) % 8 + 1;
    c.channel = gpio % 2 + 1;
    return c;
}

constexpr std::array<PinCaps, 27> pico2_pins{{
    GP(0, 0, "UART0 TX"),
    GP(1, 0, "UART0 RX"),
    GP(2, 0, ""),
    GP(3, 0, ""),
    GP(4, 0, "I2C0 SDA by default"),
    GP(5, 0, "I2C0 SCL by default"),
    GP(6, 0, ""),
    GP(7, 0, ""),
    GP(8, 0, ""),
    GP(9, 0, ""),
    GP(10, 0, ""),
    GP(11, 0, ""),
    GP(12, 0, ""),
    GP(13, 0, ""),
    GP(14, 0, ""),
    GP(15, 0, ""),
    GP(16, 0, ""),
    GP(17, 0, ""),
    GP(18, 0, ""),
    GP(19, 0, ""),
    GP(20, 0, ""),
    GP(21, 0, ""),
    GP(22, 0, ""),
    GP(25, 0, "the LED (lit high)"),
    GP(26, 1, "ADC0"),
    GP(27, 1, "ADC1"),
    GP(28, 1, "ADC2"),
}};

// The two 20-pin headers with the USB connector up, component side seen (pins 1–20 down the left,
// 40–21 down the right); the debug header at the bottom end.
constexpr std::array<HeaderPin, 20> pico_left{{
    {0, "GP0"},   {1, "GP1"},   {-1, "GND"},  {2, "GP2"},  {3, "GP3"},   {4, "GP4"},   {5, "GP5"},
    {-1, "GND"},  {6, "GP6"},   {7, "GP7"},   {8, "GP8"},  {9, "GP9"},   {-1, "GND"},  {10, "GP10"},
    {11, "GP11"}, {12, "GP12"}, {13, "GP13"}, {-1, "GND"}, {14, "GP14"}, {15, "GP15"},
}};
constexpr std::array<HeaderPin, 20> pico_right{{
    {-1, "VBUS"}, {-1, "VSYS"}, {-1, "GND"},  {-1, "3V3_EN"}, {-1, "3V3"},
    {-1, "VREF"}, {28, "GP28"}, {-1, "AGND"}, {27, "GP27"},   {26, "GP26"},
    {-1, "RUN"},  {22, "GP22"}, {-1, "GND"},  {21, "GP21"},   {20, "GP20"},
    {19, "GP19"}, {18, "GP18"}, {-1, "GND"},  {17, "GP17"},   {16, "GP16"},
}};
constexpr std::array<HeaderPin, 3> pico_swd{{
    {-1, "SWCLK"},
    {-1, "GND"},
    {-1, "SWDIO"},
}};
constexpr std::array<HeaderPin, 1> pico_onboard{{{25, "LED"}}};
// I2C (function 3): GPIO n is on I2C(n / 2 mod 2), SDA when even
constexpr std::array<int, 7> pico_i2c0_sda{0, 4, 8, 12, 16, 20, 28};
constexpr std::array<int, 6> pico_i2c0_scl{1, 5, 9, 13, 17, 21};
constexpr std::array<int, 7> pico_i2c1_sda{2, 6, 10, 14, 18, 22, 26};
constexpr std::array<int, 6> pico_i2c1_scl{3, 7, 11, 15, 19, 27};
const std::array<I2cPins, 2> pico2_i2c{{
    {1, pico_i2c0_sda, pico_i2c0_scl},
    {2, pico_i2c1_sda, pico_i2c1_scl},
}};
// UART (function 2, TX and RX; the pairs of function 11 are left out)
constexpr std::array<int, 4> pico_uart0_tx{0, 12, 16, 28};
constexpr std::array<int, 3> pico_uart0_rx{1, 13, 17};
constexpr std::array<int, 3> pico_uart1_tx{8, 20, 4};
constexpr std::array<int, 3> pico_uart1_rx{9, 21, 5};
const std::array<UartPins, 2> pico2_uart{{
    {1, pico_uart0_tx, pico_uart0_rx},
    {2, pico_uart1_tx, pico_uart1_rx},
}};
// picotool: the ROM's boot loader over USB (the firmware's own 1200-baud reset into it, or
// BOOTSEL held at plug-in); cmsis-dap: a Debug Probe on the SWD header
constexpr std::array<std::string_view, 2> pico2_uploads{"picotool", "cmsis-dap"};

const std::array<Board, 4> all_boards{{
    Board{.id = "esp32dev",
          .title = "ESP32-WROOM-32",
          .node = "esp32",
          .family = Family::Esp32,
          .pins = esp32_pins,
          .left = module_left,
          .right = module_right,
          .bottom = module_bottom,
          .onboard = {},
          .sda = 21,
          .scl = 22,
          .reserved = esp32_reserved,
          .link = esp32_link,
          .led = 2,
          .led_low = false,
          .i2c_buses = 2,
          .pio_machines = 0,
          .i2c = {},
          .uarts = 2, // UART1, UART2: UART0 is the link's
          .uart = {},
          .pwm_channels = 16,
          .uploads = {},
          .links = {},
          .name = "ESP32",
          .maker = "Espressif · Wi-Fi · BT",
          .specs = "240 MHz · 4 MB flash",
          .doc = "An ESP32 on a serial port with a firmware made here: a middle click opens the "
                 "firmware designer (pins as inputs, outputs, ADC, PWM, DAC, touch, servo; I2C "
                 "sensors; stepper drivers) and flashes the board through PlatformIO. Inlets are "
                 "the board's outputs, outlets its inputs and sensor readings.",
          .touch_rises = false},
    Board{.id = "esp32-s3-devkitc-1",
          .title = "ESP32-S3-WROOM-1",
          .node = "esp32s3",
          .family = Family::Esp32,
          .pins = s3_pins,
          .left = s3_left,
          .right = s3_right,
          .bottom = s3_bottom,
          .onboard = {},
          .sda = 8,
          .scl = 9,
          .reserved = s3_reserved,
          .link = {},
          .led = -1, // an RGB LED (WS2812), not a pin to drive
          .led_low = false,
          .i2c_buses = 2,
          .pio_machines = 0,
          .i2c = {},
          .uarts = 2, // UART1, UART2: UART0 is the link's
          .uart = {},
          .pwm_channels = 8,
          .uploads = {},
          .links = s3_links,
          .name = "ESP32-S3",
          .maker = "Espressif · Wi-Fi · BLE 5",
          .specs = "240 MHz · 2 cores · 8 MB flash",
          .doc = "An ESP32-S3 on its USB port (or UART0) with a firmware made here: a middle "
                 "click opens the firmware designer (pins as inputs, outputs, ADC, PWM, touch, "
                 "servo; I2C sensors; stepper drivers) and flashes the board through PlatformIO. "
                 "Inlets are the board's outputs, outlets its inputs and sensor readings.",
          .touch_rises = true},
    Board{.id = "blackpill_f411ce",
          .title = "Black Pill STM32F411CE",
          .node = "blackpill",
          .family = Family::Stm32,
          .pins = blackpill_pins,
          .left = pill_left,
          .right = pill_right,
          .bottom = pill_swd,
          .onboard = {},
          .sda = PB(7),
          .scl = PB(6),
          .reserved = blackpill_reserved,
          .link = blackpill_reserved,
          .led = PC(13),
          .led_low = true,
          .i2c_buses = 3,
          .pio_machines = 0,
          .i2c = blackpill_i2c,
          .uarts = 2,
          .uart = blackpill_uart,
          .pwm_channels = 0,
          .uploads = blackpill_uploads,
          .links = {},
          .name = "Black Pill",
          .maker = "WeAct",
          .specs = "100 MHz · 512 KB flash",
          .doc = "A Black Pill (STM32F411CE) on its USB port with a firmware made here: a middle "
                 "click opens the firmware designer (pins as inputs, outputs, ADC, PWM, servo; I2C "
                 "sensors; stepper drivers) and flashes the board through PlatformIO (DFU: BOOT0 "
                 "held at reset, or an ST-Link). Inlets are the board's outputs, outlets its "
                 "inputs and sensor readings.",
          .touch_rises = false},
    Board{.id = "rpipico2",
          .title = "Raspberry Pi Pico 2",
          .node = "pico2",
          .family = Family::Rp2,
          .pins = pico2_pins,
          .left = pico_left,
          .right = pico_right,
          .bottom = pico_swd,
          .onboard = pico_onboard,
          .sda = 4,
          .scl = 5,
          .reserved = {},
          .link = {},
          .led = 25,
          .led_low = false,
          .i2c_buses = 2,
          .pio_machines = 12,
          .i2c = pico2_i2c,
          .uarts = 2,
          .uart = pico2_uart,
          .pwm_channels = 0,
          .uploads = pico2_uploads,
          .links = {},
          .name = "Pico 2",
          .maker = "Raspberry Pi",
          .specs = "150 MHz · 4 MB flash",
          .doc = "A Raspberry Pi Pico 2 (RP2350) on its USB port with a firmware made here: a "
                 "middle click opens the firmware designer (pins as inputs, outputs, ADC, PWM, "
                 "servo; I2C sensors; stepper drivers; bridge ADCs read by the PIO) and flashes "
                 "the board through PlatformIO (picotool over USB, or a Debug Probe). Inlets are "
                 "the board's outputs, outlets its inputs and sensor readings.",
          .touch_rises = false},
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
        return output;
    case Mode::Pwm:
    case Mode::Servo:
        return output && timer != 0;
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

std::string Board::pin_name(int gpio) const
{
    if (family == Family::Stm32)
        return std::format("P{}{}", static_cast<char>('A' + gpio / 16), gpio % 16);
    if (family == Family::Rp2)
        return std::format("GP{}", gpio);
    return std::format("GPIO {}", gpio);
}

std::string Board::timer_name(int timer) const
{
    if (family == Family::Rp2)
        return std::format("PWM slice {}", timer - 1);
    return std::format("TIM{}", timer);
}

std::string Board::pwm_name(const PinCaps &caps) const
{
    if (caps.timer <= 0)
        return {};
    if (family == Family::Rp2)
        return std::format("{} {}", timer_name(caps.timer), caps.channel == 1 ? 'A' : 'B');
    return std::format("{} CH{}", timer_name(caps.timer), caps.channel);
}

std::string Board::code_pin(int gpio) const
{
    if (family == Family::Stm32)
        return pin_name(gpio);
    return std::to_string(gpio);
}

std::string Board::port_pin(int gpio) const
{
    std::string s = code_pin(gpio);
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int Board::i2c_controller(int sda_pin, int scl_pin) const noexcept
{
    if (i2c.empty())
        return 1;
    for (const I2cPins &c : i2c)
        if (std::ranges::contains(c.sda, sda_pin) && std::ranges::contains(c.scl, scl_pin))
            return c.controller;
    return 0;
}

std::string Board::i2c_name(int controller) const
{
    if (controller < 0)
        return "PIO";
    return std::format("I2C{}", family == Family::Stm32 ? controller : controller - 1);
}

int Board::uart_controller(int tx, int rx) const noexcept
{
    if (uart.empty())
        return 1;
    for (const UartPins &u : uart)
        if (std::ranges::contains(u.tx, tx) && std::ranges::contains(u.rx, rx))
            return u.controller;
    return 0;
}

std::string Board::uart_name(int controller) const
{
    if (family == Family::Stm32)
        return std::format("USART{}", controller);
    return std::format("UART{}", family == Family::Rp2 ? controller - 1 : controller);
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

const Board *board_of_node(std::string_view node) noexcept
{
    const auto it = std::ranges::find(all_boards, node, &Board::node);
    return it == all_boards.end() ? nullptr : &*it;
}

bool is_firmware_node(std::string_view node) noexcept
{
    return board_of_node(node) != nullptr;
}

} // namespace hy::esp32
