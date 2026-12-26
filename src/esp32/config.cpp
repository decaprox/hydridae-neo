#include "hy/esp32/config.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <set>
#include <tuple>

#include <nlohmann/json.hpp>

#include "hy/esp32/wire.hpp"

namespace hy::esp32 {

namespace {

/// The RP2350's system clock under Arduino-Pico (its PWM slices count it).
constexpr double rp2_clock_hz = 150e6;
/// RP2350-E9: on the A2 chips (the first Pico 2s) an input with the internal pull-down can stick
/// near 2 V once driven high; the A4 ones are mended.
constexpr std::string_view rp2_e9 =
    "the internal pull-down may not pull it low on an RP2350 A2 (erratum E9): an external one "
    "(8.2 kΩ or less) is surer";

using json = nlohmann::json;

constexpr std::array<int, 2> bh1750_addrs{0x23, 0x5C};
constexpr std::array<std::string_view, 1> bh1750_fields{"lux"};
constexpr std::array<std::string_view, 1> bh1750_units{"lx"};
constexpr std::array<int, 2> sht31_addrs{0x44, 0x45};
constexpr std::array<std::string_view, 2> sht31_fields{"temperature", "humidity"};
constexpr std::array<std::string_view, 2> sht31_units{"°C", "%"};
constexpr std::array<int, 2> mpu6050_addrs{0x68, 0x69};
constexpr std::array<std::string_view, 6> mpu6050_fields{"ax", "ay", "az", "gx", "gy", "gz"};
constexpr std::array<std::string_view, 6> mpu6050_units{"g", "g", "g", "°/s", "°/s", "°/s"};
constexpr std::array<int, 1> bmp180_addrs{0x77};
// raw: the pressure ADC count before the compensation (19 bits: ultra high resolution)
constexpr std::array<std::string_view, 3> bmp180_fields{"temperature", "pressure", "raw"};
constexpr std::array<std::string_view, 3> bmp180_units{"°C", "hPa", "count"};

// The firmware has a reader for each (hylink.h, sensor_init/sensor_read).
const std::array<SensorType, 4> all_sensors{{
    {"bh1750", "BH1750 light", 0x23, bh1750_addrs, bh1750_fields, bh1750_units},
    {"sht31", "SHT31 temperature, humidity", 0x44, sht31_addrs, sht31_fields, sht31_units},
    {"mpu6050", "MPU-6050 accelerometer, gyroscope", 0x68, mpu6050_addrs, mpu6050_fields,
     mpu6050_units},
    {"bmp180", "BMP180 temperature, pressure, raw pressure", 0x77, bmp180_addrs, bmp180_fields,
     bmp180_units},
}};

constexpr std::array<std::string_view, 3> mhz19b_fields{"co2", "temperature", "ready"};
constexpr std::array<std::string_view, 3> mhz19b_units{"ppm", "°C", flag_unit};
constexpr std::array<std::string_view, 3> mhz19b_field_docs{
    "", "inside its case, whole degrees",
    "1 once it has answered for 3 minutes (its warm-up), 0 before and while it does not answer"};
constexpr std::array<std::string_view, 1> mhz19b_commands{"calibrate"};
constexpr std::array<std::string_view, 1> mhz19b_command_docs{
    "the air now becomes 400 ppm, kept by the sensor (first 20 minutes in fresh air)"};

// The firmware has a reader for each (hylink.h, mhz19_step).
const std::array<UartSensorType, 1> all_uart_sensors{{
    {"mhz19b", "MH-Z19B CO2", 9600, 0.2, 1, mhz19b_fields, mhz19b_units, mhz19b_field_docs,
     mhz19b_commands, mhz19b_command_docs},
}};

const std::array<BridgeChip, 4> all_bridges{{
    {"hx711", "HX711", {"A, gain 128", "B, gain 32", "A, gain 64"}, 80},
    {"hx710a", "HX710A", {"differential, 10 Hz", "temperature", "differential, 40 Hz"}, 40},
    {"hx710b", "HX710B", {"differential, 10 Hz", "DVDD − AVDD", "differential, 40 Hz"}, 40},
    {"tm7711", "TM7711", {"differential, 10 Hz", "temperature, 40 Hz", "differential, 40 Hz"}, 40},
}};

std::string_view pull_name(Pull p)
{
    return p == Pull::Up ? "up" : p == Pull::Down ? "down" : "none";
}
Pull parse_pull(const std::string &s)
{
    return s == "up" ? Pull::Up : s == "down" ? Pull::Down : Pull::None;
}
std::string_view units_name(Units u)
{
    return u == Units::Raw ? "raw" : u == Units::Volts ? "volts" : "norm";
}

template <class T>
T get_or(const json &j, const char *key, T dflt)
{
    const auto it = j.find(key);
    if (it == j.end() || it->is_null())
        return dflt;
    return it->get<T>();
}

std::expected<PinConfig, std::string> parse_pin(const json &j)
{
    if (!j.is_object())
        return std::unexpected("a pin must be an object");
    PinConfig p;
    p.gpio = get_or<int>(j, "gpio", -1);
    const std::string mode = get_or<std::string>(j, "mode", "off");
    const auto m = parse_mode(mode);
    if (!m)
        return std::unexpected(std::format("GPIO {}: unknown mode `{}`", p.gpio, mode));
    p.mode = *m;
    p.name = get_or<std::string>(j, "name", "");
    const std::string pull = get_or<std::string>(j, "pull", "none");
    p.pull = parse_pull(pull);
    p.invert = get_or<bool>(j, "invert", false);
    p.debounce_ms = get_or<int>(j, "debounce", 5);
    p.rate_hz = get_or<double>(j, "rate", 50);
    const std::string units = get_or<std::string>(j, "units", "norm");
    p.units = units == "raw" ? Units::Raw : units == "volts" ? Units::Volts : Units::Norm;
    p.pwm_freq = get_or<int>(j, "freq", 5000);
    p.pwm_bits = get_or<int>(j, "bits", 10);
    p.initial = get_or<double>(j, "initial", 0);
    if (const auto it = j.find("safe"); it != j.end() && !it->is_null())
        p.safe = it->get<double>();
    return p;
}

json pin_json(const PinConfig &p)
{
    // only what the mode uses, so that the hash does not change with a hidden field
    json j = {{"gpio", p.gpio}, {"mode", mode_name(p.mode)}};
    if (!p.name.empty())
        j["name"] = p.name;
    switch (p.mode) {
    case Mode::In:
        j["pull"] = pull_name(p.pull);
        j["invert"] = p.invert;
        j["debounce"] = p.debounce_ms;
        break;
    case Mode::Out:
        j["invert"] = p.invert;
        j["initial"] = p.initial;
        if (p.safe)
            j["safe"] = *p.safe;
        break;
    case Mode::Adc:
        j["rate"] = p.rate_hz;
        j["units"] = units_name(p.units);
        break;
    case Mode::Touch:
        j["rate"] = p.rate_hz;
        break;
    case Mode::Pwm:
        j["freq"] = p.pwm_freq;
        j["bits"] = p.pwm_bits;
        j["initial"] = p.initial;
        if (p.safe)
            j["safe"] = *p.safe;
        break;
    case Mode::Dac:
    case Mode::Servo:
        j["initial"] = p.initial;
        if (p.safe)
            j["safe"] = *p.safe;
        break;
    case Mode::Off:
        break;
    }
    return j;
}

std::string hex(int addr)
{
    return std::format("0x{:02X}", addr);
}

} // namespace

std::span<const SensorType> sensor_types() noexcept
{
    return all_sensors;
}

const SensorType *sensor_type(std::string_view id) noexcept
{
    const auto it = std::ranges::find(all_sensors, id, &SensorType::id);
    return it == all_sensors.end() ? nullptr : &*it;
}

Config default_config(std::string_view board_id)
{
    Config c;
    const Board *b = board(board_id);
    if (!b)
        b = &default_board();
    c.board = b->id;
    PinConfig led;
    if (b->led < 0) // no LED a pin drives
        return c;
    led.gpio = b->led;
    led.mode = Mode::Out;
    led.name = "led";
    led.invert = b->led_low;
    c.pins.push_back(led);
    return c;
}

std::expected<Config, std::string> parse_config(std::string_view text)
{
    try {
        const json j = json::parse(text);
        if (!j.is_object())
            return std::unexpected("the firmware config must be a JSON object");
        Config c;
        c.board = get_or<std::string>(j, "board", "esp32dev");
        c.baud = get_or<std::uint32_t>(j, "baud", 921600);
        c.failsafe_ms = get_or<std::uint32_t>(j, "failsafe", 2000);
        c.upload = get_or<std::string>(j, "upload", "");
        c.link = get_or<std::string>(j, "link", "");
        if (const auto it = j.find("pins"); it != j.end() && it->is_array())
            for (const json &p : *it) {
                auto pin = parse_pin(p);
                if (!pin)
                    return std::unexpected(pin.error());
                c.pins.push_back(std::move(*pin));
            }
        if (const auto it = j.find("buses"); it != j.end() && it->is_array())
            for (const json &b : *it) {
                const Board *brd = board(c.board);
                if (!b.is_object())
                    return std::unexpected("a bus must be an object");
                BusConfig bus;
                bus.kind = get_or<std::string>(b, "kind", "i2c");
                bus.name = get_or<std::string>(b, "name", bus.kind);
                if (bus.kind == "stepper") {
                    bus.step = get_or<int>(b, "step", -1);
                    bus.dir = get_or<int>(b, "dir", -1);
                    bus.en = get_or<int>(b, "en", -1);
                    bus.home = get_or<int>(b, "home", -1);
                    bus.home_pull = parse_pull(get_or<std::string>(b, "home_pull", "up"));
                    bus.home_low = get_or<bool>(b, "home_low", true);
                    bus.dir_invert = get_or<bool>(b, "dir_invert", false);
                    bus.en_high = get_or<bool>(b, "en_high", false);
                    bus.max_speed = get_or<double>(b, "speed", 1000);
                    bus.accel = get_or<double>(b, "accel", 2000);
                    bus.rate_hz = get_or<double>(b, "rate", 20);
                    bus.enabled = get_or<bool>(b, "enabled", true);
                    c.buses.push_back(std::move(bus));
                    continue;
                }
                if (bus.kind == "hx711") {
                    bus.dout = get_or<int>(b, "dout", -1);
                    bus.sck = get_or<int>(b, "sck", -1);
                    bus.chip = get_or<std::string>(b, "chip", "hx711");
                    bus.pulses = get_or<int>(b, "pulses", 25);
                    bus.rate_hz = get_or<double>(b, "rate", 10);
                    bus.offset = get_or<double>(b, "offset", 0);
                    bus.scale = get_or<double>(b, "scale", 1);
                    bus.unit = get_or<std::string>(b, "unit", "");
                    c.buses.push_back(std::move(bus));
                    continue;
                }
                if (bus.kind == "uart") {
                    bus.tx = get_or<int>(b, "tx", -1);
                    bus.rx = get_or<int>(b, "rx", -1);
                    if (const auto d = b.find("devices"); d != b.end() && d->is_array())
                        for (const json &dj : *d) {
                            DeviceConfig dev;
                            dev.type = get_or<std::string>(dj, "type", "");
                            dev.name = get_or<std::string>(dj, "name", "");
                            const UartSensorType *t = uart_sensor_type(dev.type);
                            dev.rate_hz = get_or<double>(dj, "rate", t ? t->rate_hz : 1);
                            dev.range = get_or<int>(dj, "range", 5000);
                            dev.abc = get_or<bool>(dj, "abc", true);
                            bus.devices.push_back(std::move(dev));
                        }
                    c.buses.push_back(std::move(bus));
                    continue;
                }
                bus.sda = get_or<int>(b, "sda", brd ? brd->sda : 21);
                bus.scl = get_or<int>(b, "scl", brd ? brd->scl : 22);
                bus.freq = get_or<int>(b, "freq", 400000);
                bus.controller = get_or<int>(b, "controller", -1);
                bus.pio = get_or<bool>(b, "pio", false);
                if (const auto d = b.find("devices"); d != b.end() && d->is_array())
                    for (const json &dj : *d) {
                        DeviceConfig dev;
                        dev.type = get_or<std::string>(dj, "type", "");
                        dev.name = get_or<std::string>(dj, "name", "");
                        dev.addr = get_or<int>(dj, "addr", -1);
                        dev.rate_hz = get_or<double>(dj, "rate", 2);
                        bus.devices.push_back(std::move(dev));
                    }
                c.buses.push_back(std::move(bus));
            }
        return c;
    } catch (const json::exception &e) {
        return std::unexpected(std::string("firmware config: ") + e.what());
    }
}

std::string to_json(const Config &c)
{
    json j = {{"board", c.board},
              {"baud", c.baud},
              {"failsafe", c.failsafe_ms},
              {"pins", json::array()},
              {"buses", json::array()}};
    if (!c.upload.empty()) // only when chosen: an ESP32's config (and its hash) stays as it was
        j["upload"] = c.upload;
    if (!c.link.empty())
        j["link"] = c.link;
    for (const PinConfig &p : c.pins)
        j["pins"].push_back(pin_json(p));
    for (const BusConfig &b : c.buses) {
        if (b.kind == "stepper") {
            json sj = {{"kind", b.kind},
                       {"name", b.name},
                       {"step", b.step},
                       {"dir", b.dir},
                       {"dir_invert", b.dir_invert},
                       {"speed", b.max_speed},
                       {"accel", b.accel},
                       {"rate", b.rate_hz}};
            if (b.en >= 0) {
                sj["en"] = b.en;
                sj["en_high"] = b.en_high;
                sj["enabled"] = b.enabled;
            }
            if (b.home >= 0) {
                sj["home"] = b.home;
                sj["home_pull"] = pull_name(b.home_pull);
                sj["home_low"] = b.home_low;
            }
            j["buses"].push_back(std::move(sj));
            continue;
        }
        if (b.kind == "hx711") {
            json hj = {{"kind", b.kind},    {"name", b.name},     {"chip", b.chip},
                       {"dout", b.dout},    {"sck", b.sck},       {"pulses", b.pulses},
                       {"rate", b.rate_hz}, {"offset", b.offset}, {"scale", b.scale}};
            if (!b.unit.empty())
                hj["unit"] = b.unit;
            j["buses"].push_back(std::move(hj));
            continue;
        }
        if (b.kind == "uart") {
            json uj = {{"kind", b.kind},
                       {"name", b.name},
                       {"tx", b.tx},
                       {"rx", b.rx},
                       {"devices", json::array()}};
            for (const DeviceConfig &d : b.devices) {
                json dj = {{"type", d.type}, {"rate", d.rate_hz}};
                if (!d.name.empty())
                    dj["name"] = d.name;
                if (d.type == "mhz19b") {
                    dj["range"] = d.range;
                    dj["abc"] = d.abc;
                }
                uj["devices"].push_back(std::move(dj));
            }
            j["buses"].push_back(std::move(uj));
            continue;
        }
        json bj = {{"kind", b.kind}, {"name", b.name}, {"sda", b.sda},
                   {"scl", b.scl},   {"freq", b.freq}, {"devices", json::array()}};
        if (b.controller >= 0) // only when chosen: an older config (and its hash) stays
            bj["controller"] = b.controller;
        if (b.pio)
            bj["pio"] = true;
        for (const DeviceConfig &d : b.devices) {
            json dj = {{"type", d.type}, {"rate", d.rate_hz}};
            if (!d.name.empty())
                dj["name"] = d.name;
            if (d.addr >= 0)
                dj["addr"] = d.addr;
            bj["devices"].push_back(std::move(dj));
        }
        j["buses"].push_back(std::move(bj));
    }
    return j.dump();
}

std::vector<std::string> problems(const Config &c)
{
    std::vector<std::string> out;
    const Board *b = board(c.board);
    if (!b) {
        out.push_back("unknown board `" + c.board + "`");
        return out;
    }
    if (c.baud < 9600 || c.baud > 2000000)
        out.push_back(std::format("baud {} is out of 9600..2000000", c.baud));
    if (!c.upload.empty() && !std::ranges::contains(b->uploads, std::string_view(c.upload)))
        out.push_back(std::format("the {} is not flashed by `{}`", b->title, c.upload));
    if (!c.link.empty() &&
        std::ranges::find(b->links, std::string_view(c.link), &Link::id) == b->links.end())
        out.push_back(std::format("the {} has no link `{}`", b->title, c.link));
    const auto pn = [b](int gpio) { return b->pin_name(gpio); };
    const std::span<const int> link = link_pins(c);
    if (c.failsafe_ms != 0 && (c.failsafe_ms < 1000 || c.failsafe_ms > 60000))
        out.push_back(std::format(
            "failsafe {} ms is out of 1000..60000 (the engine pings every 500 ms; 0: off)",
            c.failsafe_ms));
    std::map<int, std::string> used; // gpio -> by what
    const auto take = [&](int gpio, const std::string &what) {
        if (std::ranges::contains(b->reserved, gpio) || std::ranges::contains(link, gpio)) {
            out.push_back(std::format("{}: {} is reserved ({})", what, pn(gpio),
                                      std::ranges::contains(link, gpio) ? "the link to the engine"
                                                                        : "the flash"));
            return false;
        }
        if (!b->pin(gpio)) {
            out.push_back(std::format("{}: {} is not on this board", what, pn(gpio)));
            return false;
        }
        if (const auto it = used.find(gpio); it != used.end()) {
            out.push_back(std::format("{} is used twice: {} and {}", pn(gpio), it->second, what));
            return false;
        }
        used.emplace(gpio, what);
        return true;
    };
    std::set<std::string> names;
    int ledc = 0;
    std::map<int, std::pair<int, std::string>> timer_freq; // STM32: timer -> its frequency, by
    std::map<std::pair<int, int>, std::string> timer_chan; // (timer, channel) -> by
    for (const PinConfig &p : c.pins) {
        if (p.mode == Mode::Off)
            continue;
        const std::string name = port_name(c, p);
        if (!take(p.gpio, name))
            continue;
        if (!b->pin(p.gpio)->can(p.mode))
            out.push_back(std::format("{} cannot be `{}`", pn(p.gpio), mode_name(p.mode)));
        if (p.pull != Pull::None && p.mode == Mode::In && !b->pin(p.gpio)->pull)
            out.push_back(std::format("{} has no internal pull resistor", pn(p.gpio)));
        if (!names.insert(name).second)
            out.push_back("two ports are named `" + name + "`");
        if ((p.mode == Mode::Adc || p.mode == Mode::Touch) && !(p.rate_hz > 0 && p.rate_hz <= 1000))
            out.push_back(std::format("{}: rate {} Hz is out of (0, 1000]", name, p.rate_hz));
        if (p.mode == Mode::Pwm) {
            if (p.pwm_bits < 1 || p.pwm_bits > 16)
                out.push_back(
                    std::format("{}: PWM resolution {} bits is out of 1..16", name, p.pwm_bits));
            if (p.pwm_freq < 1 || p.pwm_freq > 40000000)
                out.push_back(
                    std::format("{}: PWM frequency {} Hz is out of range", name, p.pwm_freq));
            else if (b->family == Family::Rp2 && p.pwm_bits >= 1 && p.pwm_bits <= 16) {
                // a slice counts 2^bits steps of the system clock / 1..256
                const double steps = std::ldexp(1.0, p.pwm_bits);
                const double hi = rp2_clock_hz / steps, lo = rp2_clock_hz / 256.0 / steps;
                if (p.pwm_freq > hi || p.pwm_freq < lo)
                    out.push_back(std::format("{}: at {} bits the PWM is {}..{} Hz", name,
                                              p.pwm_bits, static_cast<int>(std::ceil(lo)),
                                              static_cast<int>(hi)));
            }
        }
        if (p.mode == Mode::Pwm || p.mode == Mode::Servo) {
            ++ledc;
            const PinCaps *caps = b->pin(p.gpio);
            if (caps->timer > 0) { // the channels of a timer share its frequency
                const int hz = p.mode == Mode::Servo ? 50 : p.pwm_freq;
                const auto [f, fresh] = timer_freq.try_emplace(caps->timer, hz, name);
                if (!fresh && f->second.first != hz)
                    out.push_back(std::format(
                        "{} ({} Hz) and {} ({} Hz) are on one timer ({}): one frequency",
                        f->second.second, f->second.first, name, hz, b->timer_name(caps->timer)));
                const auto [ch, chfresh] =
                    timer_chan.try_emplace({caps->timer, caps->channel}, name);
                if (!chfresh)
                    out.push_back(std::format("{} and {} are on one timer channel ({})", ch->second,
                                              name, b->pwm_name(*caps)));
            }
        }
    }
    if (b->pwm_channels > 0 && ledc > b->pwm_channels)
        out.push_back(std::format("{} PWM and servo pins: the {} has {} LEDC channels", ledc,
                                  b->title, b->pwm_channels));
    if (std::ranges::count_if(
            c.buses, [](const BusConfig &x) { return x.kind == "i2c" && !x.pio; }) > b->i2c_buses)
        out.push_back(std::format("the {} has {} I2C controllers: at most {} I2C buses{}", b->title,
                                  b->i2c_buses, b->i2c_buses,
                                  b->pio_machines ? " on them (more on the PIO)" : ""));
    if (b->pio_machines && pio_machines_left(c) < 0)
        out.push_back(std::format("PIO I2C buses and bridge ADCs: the {} has {} PIO state machines",
                                  b->title, b->pio_machines));
    std::map<int, std::string> controllers; // I2C controller -> its bus
    const std::vector<int> bus_controllers = i2c_controllers(c);
    if (std::ranges::count(c.buses, std::string("stepper"), &BusConfig::kind) > 8)
        out.push_back("at most eight steppers");
    if (std::ranges::count(c.buses, std::string("hx711"), &BusConfig::kind) > 8)
        out.push_back("at most eight bridge ADCs");
    if (std::ranges::count(c.buses, std::string("uart"), &BusConfig::kind) > b->uarts)
        out.push_back(std::format("the {} has {} UARTs for sensors", b->title, b->uarts));
    std::map<int, std::string> uarts; // UART -> its bus
    const std::vector<int> bus_uarts = uart_controllers(c);
    for (const BusConfig &bus : c.buses) {
        if (bus.kind == "stepper") {
            const auto out_pin = [&](int gpio, const char *what) {
                const std::string w = bus.name + " " + what;
                if (gpio < 0) {
                    out.push_back(w + ": no pin");
                    return;
                }
                if (take(gpio, w) && !b->pin(gpio)->output)
                    out.push_back(std::format("{}: {} is input only", w, pn(gpio)));
            };
            out_pin(bus.step, "STEP");
            out_pin(bus.dir, "DIR");
            if (bus.en >= 0)
                out_pin(bus.en, "EN");
            if (bus.home >= 0 && take(bus.home, bus.name + " HOME")) {
                const PinCaps *caps = b->pin(bus.home);
                if (!caps->input)
                    out.push_back(
                        std::format("{} HOME: {} cannot be an input", bus.name, pn(bus.home)));
                if (bus.home_pull != Pull::None && !caps->pull)
                    out.push_back(std::format("{} HOME: {} has no internal pull resistor", bus.name,
                                              pn(bus.home)));
            }
            if (!(bus.max_speed > 0 && bus.max_speed <= max_step_rate))
                out.push_back(std::format("{}: speed {} steps/s is out of (0, {}]", bus.name,
                                          bus.max_speed, max_step_rate));
            if (!(bus.accel >= 0 && bus.accel <= 1e6))
                out.push_back(std::format("{}: acceleration {} steps/s² is out of [0, 1000000]",
                                          bus.name, bus.accel));
            if (!(bus.rate_hz > 0 && bus.rate_hz <= 1000))
                out.push_back(
                    std::format("{}: rate {} Hz is out of (0, 1000]", bus.name, bus.rate_hz));
            continue;
        }
        if (bus.kind == "hx711") {
            if (bus.dout < 0)
                out.push_back(bus.name + " DOUT: no pin");
            else if (take(bus.dout, bus.name + " DOUT") && !b->pin(bus.dout)->input)
                out.push_back(
                    std::format("{} DOUT: {} cannot be an input", bus.name, pn(bus.dout)));
            if (bus.sck < 0)
                out.push_back(bus.name + " SCK: no pin");
            else if (take(bus.sck, bus.name + " SCK") && !b->pin(bus.sck)->output)
                out.push_back(std::format("{} SCK: {} is input only", bus.name, pn(bus.sck)));
            const BridgeChip *chip = bridge_chip(bus.chip);
            if (!chip)
                out.push_back(bus.name + ": unknown chip `" + bus.chip + "`");
            if (bus.pulses < 25 || bus.pulses > 27)
                out.push_back(std::format("{}: {} pulses: 25, 26 or 27", bus.name, bus.pulses));
            if (!(bus.rate_hz > 0 && bus.rate_hz <= (chip ? chip->max_hz : 80)))
                out.push_back(std::format("{}: rate {} Hz is out of (0, {}]", bus.name, bus.rate_hz,
                                          chip ? chip->max_hz : 80));
            if (!std::isfinite(bus.offset) || !std::isfinite(bus.scale) || bus.scale == 0)
                out.push_back(bus.name + ": the offset and a scale other than 0 must be numbers");
            continue;
        }
        if (bus.kind == "uart") {
            bool ok = true; // both pins are there to take
            if (bus.tx < 0) {
                out.push_back(bus.name + " TX: no pin");
                ok = false;
            } else if (!take(bus.tx, bus.name + " TX"))
                ok = false;
            else if (!b->pin(bus.tx)->output)
                out.push_back(std::format("{} TX: {} is input only", bus.name, pn(bus.tx)));
            if (bus.rx < 0) {
                out.push_back(bus.name + " RX: no pin");
                ok = false;
            } else if (!take(bus.rx, bus.name + " RX"))
                ok = false;
            else if (!b->pin(bus.rx)->input)
                out.push_back(std::format("{} RX: {} cannot be an input", bus.name, pn(bus.rx)));
            const int u = bus_uarts[static_cast<std::size_t>(&bus - c.buses.data())];
            if (ok && u == 0 && !b->uart.empty())
                out.push_back(std::format("{}: TX {} and RX {} are not the pins of one UART",
                                          bus.name, pn(bus.tx), pn(bus.rx)));
            if (u > 0)
                if (const auto [it, fresh] = uarts.try_emplace(u, bus.name); !fresh)
                    out.push_back(std::format("{} and {} are both on {}", it->second, bus.name,
                                              b->uart_name(u)));
            if (bus.devices.size() > 1)
                out.push_back(bus.name + ": one sensor on a UART");
            for (const DeviceConfig &d : bus.devices) {
                const UartSensorType *t = uart_sensor_type(d.type);
                if (!t) {
                    out.push_back(bus.name + ": unknown UART sensor `" + d.type + "`");
                    continue;
                }
                const std::string &name = d.name.empty() ? d.type : d.name;
                if (!(d.rate_hz >= 0.001 && d.rate_hz <= t->max_hz))
                    out.push_back(std::format("{}: rate {} Hz is out of [0.001, {}]", name,
                                              d.rate_hz, t->max_hz));
                if (d.type == "mhz19b" && d.range != 2000 && d.range != 5000 && d.range != 10000)
                    out.push_back(
                        std::format("{}: range {} ppm: 2000, 5000 or 10000", name, d.range));
            }
            continue;
        }
        if (bus.kind != "i2c") {
            out.push_back("unknown bus `" + bus.kind + "`");
            continue;
        }
        const bool sda_ok = take(bus.sda, bus.name + " SDA");
        const bool scl_ok = take(bus.scl, bus.name + " SCL");
        const int ctl = bus_controllers[static_cast<std::size_t>(&bus - c.buses.data())];
        if (bus.pio) {
            if (!b->pio_machines)
                out.push_back(std::format("{}: the {} has no PIO", bus.name, b->title));
            else if (bus.scl != bus.sda + 1)
                out.push_back(std::format("{}: on the PIO, SCL is the pin after SDA ({})", bus.name,
                                          pn(bus.sda + 1)));
        } else if (b->i2c.empty() && bus.controller >= b->i2c_buses)
            out.push_back(std::format("{}: the {} has no I2C{} (I2C0…I2C{})", bus.name, b->title,
                                      bus.controller, b->i2c_buses - 1));
        else if (sda_ok && scl_ok && !b->i2c.empty() && ctl == 0)
            out.push_back(std::format("{}: SDA {} and SCL {} are not the pins of one I2C "
                                      "controller",
                                      bus.name, pn(bus.sda), pn(bus.scl)));
        if (ctl > 0)
            if (const auto [it, fresh] = controllers.try_emplace(ctl, bus.name); !fresh)
                out.push_back(std::format("{} and {} are both on {}", it->second, bus.name,
                                          b->i2c_name(ctl)));
        if (bus.freq < 10000 || bus.freq > 1000000)
            out.push_back(
                std::format("{}: clock {} Hz is out of 10 kHz..1 MHz", bus.name, bus.freq));
        std::set<int> addrs;
        for (const DeviceConfig &d : bus.devices) {
            const SensorType *t = sensor_type(d.type);
            if (!t) {
                out.push_back(bus.name + ": unknown sensor `" + d.type + "`");
                continue;
            }
            const int addr = d.addr < 0 ? t->addr : d.addr;
            if (!std::ranges::contains(t->addrs, addr))
                out.push_back(std::format("{}: {} cannot be at {}", bus.name, t->id, hex(addr)));
            if (!addrs.insert(addr).second)
                out.push_back(std::format("{}: two devices at {}", bus.name, hex(addr)));
            if (!(d.rate_hz > 0 && d.rate_hz <= 200))
                out.push_back(std::format("{}: rate {} Hz is out of (0, 200]",
                                          d.name.empty() ? d.type : d.name, d.rate_hz));
        }
    }
    for (const Channel &ch : channels(c))
        if (ch.pin < 0 && !names.insert(ch.name).second)
            out.push_back("two ports are named `" + ch.name + "`");
    if (channels(c).size() > wire::max_channels)
        out.push_back(std::format("more than {} ports", wire::max_channels));
    return out;
}

std::vector<std::string> warnings(const Config &c)
{
    std::vector<std::string> out;
    const Board *b = board(c.board);
    if (!b)
        return out;
    for (const PinConfig &p : c.pins) {
        const PinCaps *caps = b->pin(p.gpio);
        if (p.mode == Mode::Off || !caps)
            continue;
        if (caps->strapping)
            out.push_back(
                std::format("{} is a strapping pin: {}", b->pin_name(p.gpio), caps->note));
        else if (caps->caution)
            out.push_back(std::format("{}: {}", b->pin_name(p.gpio), caps->note));
        if (b->family == Family::Rp2 && p.mode == Mode::In && p.pull == Pull::Down)
            out.push_back(std::format("{}: {}", b->pin_name(p.gpio), rp2_e9));
    }
    if (b->family == Family::Rp2)
        for (const BusConfig &bus : c.buses)
            if (bus.kind == "stepper" && bus.home >= 0 && bus.home_pull == Pull::Down)
                out.push_back(std::format("{} HOME: {}", bus.name, rp2_e9));
    return out;
}

std::string port_name(const Config &c, const PinConfig &p)
{
    if (!p.name.empty())
        return p.name;
    const Board *b = board(c.board);
    if (b && b->family == Family::Stm32)
        return std::format("{}_{}", mode_name(p.mode), b->port_pin(p.gpio));
    return std::format("{}{}", mode_name(p.mode), p.gpio);
}

std::optional<std::pair<int, int>> i2c_pins_for(const Config &c, int controller, int except_bus)
{
    const Board *b = board(c.board);
    if (!b)
        return std::nullopt;
    const auto it = std::ranges::find(b->i2c, controller, &I2cPins::controller);
    if (controller == pio_i2c ? !b->pio_machines
        : b->i2c.empty()      ? controller < 1 || controller > b->i2c_buses
                              : it == b->i2c.end())
        return std::nullopt;
    std::set<int> used(link_pins(c).begin(), link_pins(c).end());
    used.insert(b->reserved.begin(), b->reserved.end());
    for (const PinConfig &p : c.pins)
        if (p.mode != Mode::Off)
            used.insert(p.gpio);
    for (std::size_t i = 0; i < c.buses.size(); ++i) {
        if (static_cast<int>(i) == except_bus)
            continue;
        for (const int g : bus_pins(c.buses[i]))
            used.insert(g);
    }
    if (controller == pio_i2c) { // two in a row, SCL after SDA: the first free pair
        const auto free = [&](int g) {
            const PinCaps *pc = b->pin(g);
            return pc && pc->input && pc->output && !pc->strapping && !pc->caution &&
                   !used.contains(g) && !std::ranges::contains(b->onboard, g, &HeaderPin::gpio);
        };
        for (const PinCaps &pc : b->pins)
            if (free(pc.gpio) && free(pc.gpio + 1))
                return std::pair{pc.gpio, pc.gpio + 1};
        return std::nullopt;
    }
    if (b->i2c.empty()) { // any two pins: the usual ones, then two free ones in a row
        const auto free = [&](int g) {
            const PinCaps *pc = b->pin(g);
            return pc && pc->input && pc->output && !pc->strapping && !pc->caution &&
                   !used.contains(g);
        };
        if (free(b->sda) && free(b->scl))
            return std::pair{b->sda, b->scl};
        for (std::size_t i = 0; i + 1 < b->pins.size(); ++i)
            if (free(b->pins[i].gpio) && free(b->pins[i + 1].gpio))
                return std::pair{b->pins[i].gpio, b->pins[i + 1].gpio};
        return std::nullopt;
    }
    // the board's usual pins first, then the controller's in order
    const auto order = [](std::span<const int> pins, int usual) {
        std::vector<int> out(pins.begin(), pins.end());
        if (const auto u = std::ranges::find(out, usual); u != out.end())
            std::rotate(out.begin(), u, u + 1);
        return out;
    };
    for (const int sda : order(it->sda, b->sda))
        for (const int scl : order(it->scl, b->scl))
            if (sda != scl && !used.contains(sda) && !used.contains(scl))
                return std::pair{sda, scl};
    return std::nullopt;
}

std::vector<int> i2c_controllers(const Config &c)
{
    std::vector<int> out(c.buses.size(), 0);
    const Board *b = board(c.board);
    if (!b)
        return out;
    if (!b->i2c.empty()) {
        for (std::size_t i = 0; i < c.buses.size(); ++i)
            if (c.buses[i].kind == "i2c")
                out[i] =
                    c.buses[i].pio ? pio_i2c : b->i2c_controller(c.buses[i].sda, c.buses[i].scl);
        return out;
    }
    std::set<int> named; // the ones a bus names; the others go to the rest in order
    for (const BusConfig &bus : c.buses)
        if (bus.kind == "i2c" && !bus.pio && bus.controller >= 0)
            named.insert(bus.controller + 1);
    int next = 1;
    for (std::size_t i = 0; i < c.buses.size(); ++i) {
        const BusConfig &bus = c.buses[i];
        if (bus.kind != "i2c")
            continue;
        if (bus.pio) {
            out[i] = pio_i2c;
            continue;
        }
        if (bus.controller >= 0) {
            out[i] = bus.controller < b->i2c_buses ? bus.controller + 1 : 0;
            continue;
        }
        while (named.contains(next))
            ++next;
        out[i] = next <= b->i2c_buses ? next : 0;
        ++next;
    }
    return out;
}

std::vector<int> uart_controllers(const Config &c)
{
    std::vector<int> out(c.buses.size(), 0);
    const Board *b = board(c.board);
    if (!b)
        return out;
    int next = 1;
    for (std::size_t i = 0; i < c.buses.size(); ++i) {
        const BusConfig &bus = c.buses[i];
        if (bus.kind != "uart")
            continue;
        if (!b->uart.empty())
            out[i] = b->uart_controller(bus.tx, bus.rx);
        else if (next <= b->uarts)
            out[i] = next++;
    }
    return out;
}

std::optional<std::pair<int, int>> uart_pins_for(const Config &c)
{
    const Board *b = board(c.board);
    if (!b)
        return std::nullopt;
    std::set<int> used(link_pins(c).begin(), link_pins(c).end());
    used.insert(b->reserved.begin(), b->reserved.end());
    for (const PinConfig &p : c.pins)
        if (p.mode != Mode::Off)
            used.insert(p.gpio);
    for (const BusConfig &bus : c.buses)
        for (const int g : bus_pins(bus))
            used.insert(g);
    const std::vector<int> taken = uart_controllers(c);
    if (b->uart.empty()) { // any pins: two free ones in a row
        if (std::ranges::count(c.buses, std::string("uart"), &BusConfig::kind) >= b->uarts)
            return std::nullopt;
        const auto free = [&](int g) {
            const PinCaps *pc = b->pin(g);
            return pc && pc->input && pc->output && !pc->strapping && !pc->caution &&
                   !used.contains(g);
        };
        for (std::size_t i = 0; i + 1 < b->pins.size(); ++i)
            if (free(b->pins[i].gpio) && free(b->pins[i + 1].gpio))
                return std::pair{b->pins[i].gpio, b->pins[i + 1].gpio};
        return std::nullopt;
    }
    for (const UartPins &u : b->uart) {
        if (std::ranges::contains(taken, u.controller))
            continue;
        for (const int tx : u.tx)
            for (const int rx : u.rx)
                if (!used.contains(tx) && !used.contains(rx))
                    return std::pair{tx, rx};
    }
    return std::nullopt;
}

int pio_machines_left(const Config &c)
{
    const Board *b = board(c.board);
    if (!b || !b->pio_machines)
        return 0;
    const auto used = std::ranges::count_if(c.buses, [](const BusConfig &x) {
        return (x.kind == "i2c" && x.pio) || x.kind == "hx711";
    });
    return b->pio_machines - static_cast<int>(used);
}

int i2c_controller_of(const Config &c, std::size_t bus)
{
    const std::vector<int> all = i2c_controllers(c);
    return bus < all.size() ? all[bus] : 0;
}

std::string link_of(const Config &c)
{
    if (!c.link.empty())
        return c.link;
    const Board *b = board(c.board);
    return b && !b->links.empty() ? std::string(b->links.front().id) : std::string();
}

std::span<const int> link_pins(const Config &c)
{
    const Board *b = board(c.board);
    if (!b)
        return {};
    if (b->links.empty())
        return b->link;
    const std::string id = link_of(c);
    const auto it = std::ranges::find(b->links, std::string_view(id), &Link::id);
    return it == b->links.end() ? b->links.front().pins : it->pins;
}

std::string upload_of(const Config &c)
{
    if (!c.upload.empty())
        return c.upload;
    const Board *b = board(c.board);
    return b && !b->uploads.empty() ? std::string(b->uploads.front()) : std::string();
}

std::span<const UartSensorType> uart_sensor_types() noexcept
{
    return all_uart_sensors;
}

const UartSensorType *uart_sensor_type(std::string_view id) noexcept
{
    const auto it = std::ranges::find(all_uart_sensors, id, &UartSensorType::id);
    return it == all_uart_sensors.end() ? nullptr : &*it;
}

std::span<const BridgeChip> bridge_chips() noexcept
{
    return all_bridges;
}

const BridgeChip *bridge_chip(std::string_view id) noexcept
{
    const auto it = std::ranges::find(all_bridges, id, &BridgeChip::id);
    return it == all_bridges.end() ? nullptr : &*it;
}

std::vector<int> bus_pins(const BusConfig &b)
{
    std::vector<int> out;
    if (b.kind == "stepper")
        out = {b.step, b.dir, b.en, b.home};
    else if (b.kind == "hx711")
        out = {b.dout, b.sck};
    else if (b.kind == "uart")
        out = {b.tx, b.rx};
    else
        out = {b.sda, b.scl};
    std::erase_if(out, [](int g) { return g < 0; });
    return out;
}

std::vector<Channel> channels(const Config &c)
{
    std::vector<Channel> out;
    std::uint8_t id = 0;
    for (std::size_t i = 0; i < c.pins.size(); ++i) {
        const PinConfig &p = c.pins[i];
        if (p.mode == Mode::Off)
            continue;
        Channel ch;
        ch.id = id++;
        ch.output = is_output(p.mode);
        ch.name = port_name(c, p);
        ch.mode = p.mode;
        ch.pin = static_cast<int>(i);
        out.push_back(std::move(ch));
    }
    for (std::size_t bi = 0; bi < c.buses.size(); ++bi) {
        const BusConfig &bus = c.buses[bi];
        if (bus.kind == "stepper") {
            const auto add = [&](StepperPort sp, std::string_view port, bool output) {
                Channel ch;
                ch.id = id++;
                ch.output = output;
                ch.name = bus.name + "." + std::string(port);
                ch.bus = static_cast<int>(bi);
                ch.stepper = sp;
                out.push_back(std::move(ch));
            };
            add(StepperPort::Target, "target", true);
            add(StepperPort::Speed, "speed", true);
            if (bus.en >= 0)
                add(StepperPort::Enable, "enable", true);
            add(StepperPort::Zero, "zero", true);
            add(StepperPort::Position, "position", false);
            if (bus.home >= 0)
                add(StepperPort::Home, "home", false);
            continue;
        }
        if (bus.kind == "hx711") {
            for (const auto &[bp, port, output] : {std::tuple{BridgePort::Value, "value", false},
                                                   {BridgePort::Tare, "tare", true}}) {
                Channel ch;
                ch.id = id++;
                ch.output = output;
                ch.name = bus.name + "." + port;
                ch.bus = static_cast<int>(bi);
                ch.bridge = bp;
                out.push_back(std::move(ch));
            }
            continue;
        }
        if (bus.kind == "uart") {
            for (std::size_t di = 0; di < bus.devices.size(); ++di) {
                const DeviceConfig &d = bus.devices[di];
                const UartSensorType *t = uart_sensor_type(d.type);
                if (!t)
                    continue;
                const auto add = [&](std::string_view port) -> Channel & {
                    Channel ch;
                    ch.id = id++;
                    ch.name = (d.name.empty() ? d.type : d.name) + "." + std::string(port);
                    ch.bus = static_cast<int>(bi);
                    ch.device = static_cast<int>(di);
                    return out.emplace_back(std::move(ch));
                };
                for (std::size_t f = 0; f < t->fields.size(); ++f)
                    add(t->fields[f]).field = static_cast<int>(f);
                for (std::size_t k = 0; k < t->commands.size(); ++k) {
                    Channel &ch = add(t->commands[k]);
                    ch.output = true;
                    ch.command = static_cast<int>(k);
                }
            }
            continue;
        }
        if (bus.kind != "i2c")
            continue;
        for (std::size_t di = 0; di < bus.devices.size(); ++di) {
            const DeviceConfig &d = c.buses[bi].devices[di];
            const SensorType *t = sensor_type(d.type);
            if (!t)
                continue;
            const std::string prefix = d.name.empty() ? std::string(t->id) : d.name;
            for (std::size_t f = 0; f < t->fields.size(); ++f) {
                Channel ch;
                ch.id = id++;
                ch.name = prefix + "." + std::string(t->fields[f]);
                ch.bus = static_cast<int>(bi);
                ch.device = static_cast<int>(di);
                ch.field = static_cast<int>(f);
                out.push_back(std::move(ch));
            }
        }
    }
    return out;
}

bool is_flag(const Config &c, const Channel &ch)
{
    if (ch.pin >= 0 || ch.bus < 0 || ch.device < 0 || ch.field < 0)
        return false;
    const BusConfig &bus = c.buses[static_cast<std::size_t>(ch.bus)];
    if (bus.kind != "uart")
        return false;
    const UartSensorType *t =
        uart_sensor_type(bus.devices[static_cast<std::size_t>(ch.device)].type);
    return t && t->units[static_cast<std::size_t>(ch.field)] == flag_unit;
}

std::uint32_t config_hash(const Config &c)
{
    std::uint32_t h = 2166136261u;
    const auto mix = [&h](std::string_view s) {
        for (const char ch : s) {
            h ^= static_cast<std::uint8_t>(ch);
            h *= 16777619u;
        }
    };
    mix(to_json(c));
    mix(std::format("/v{}", wire::version));
    // a UART sensor's ports: a board flashed before one was added is told from this
    for (const Channel &ch : channels(c))
        if (ch.pin < 0 && c.buses[static_cast<std::size_t>(ch.bus)].kind == "uart")
            mix("/" + ch.name);
    return h;
}

std::uint32_t to_wire(const Config &c, const Channel &ch, double v)
{
    if (!std::isfinite(v))
        return 0;
    switch (ch.stepper) {
    case StepperPort::Target: // two's complement on the wire
        return static_cast<std::uint32_t>(
            static_cast<std::int32_t>(std::llround(std::clamp(v, -2147483647.0, 2147483647.0))));
    case StepperPort::Speed:
        return static_cast<std::uint32_t>(std::lround(std::clamp(v, 0.0, max_step_rate)));
    case StepperPort::Enable:
        return v != 0 ? 1 : 0;
    case StepperPort::Zero:
        return 1;
    default:
        break;
    }
    if (ch.bridge == BridgePort::Tare || ch.command >= 0)
        return 1;
    if (ch.pin < 0)
        return 0;
    const PinConfig &p = c.pins[static_cast<std::size_t>(ch.pin)];
    const auto clamp01 = [](double x) { return std::clamp(x, 0.0, 1.0); };
    switch (p.mode) {
    case Mode::Out:
        return (v != 0) != p.invert ? 1 : 0;
    case Mode::Pwm: {
        const double top = std::ldexp(1.0, p.pwm_bits) - 1;
        return static_cast<std::uint32_t>(std::lround(clamp01(v) * top));
    }
    case Mode::Dac:
        return static_cast<std::uint32_t>(std::lround(clamp01(v) * 255));
    case Mode::Servo: // 0..180 degrees -> 500..2500 us
        return static_cast<std::uint32_t>(
            std::lround(500 + std::clamp(v, 0.0, 180.0) / 180 * 2000));
    default:
        return 0;
    }
}

double from_wire(const Config &c, const Channel &ch, std::uint32_t raw)
{
    if (ch.stepper == StepperPort::Position)
        return static_cast<std::int32_t>(raw);
    if (ch.bridge == BridgePort::Value) { // the signed count, less the board's tare
        const BusConfig &b = c.buses[static_cast<std::size_t>(ch.bus)];
        return (static_cast<std::int32_t>(raw) - b.offset) * b.scale;
    }
    if (ch.pin < 0)
        return raw;
    const PinConfig &p = c.pins[static_cast<std::size_t>(ch.pin)];
    switch (p.mode) {
    case Mode::In:
        return raw ? 1 : 0; // the board inverts
    case Mode::Adc:
        switch (p.units) {
        case Units::Norm:
            return raw / 4095.0;
        case Units::Volts:
            return raw / 1000.0; // the board sends millivolts
        case Units::Raw:
            return raw;
        }
        return raw;
    default:
        return raw;
    }
}

} // namespace hy::esp32
