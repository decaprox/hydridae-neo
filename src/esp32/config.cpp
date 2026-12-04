#include "hy/esp32/config.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include <nlohmann/json.hpp>

#include "hy/esp32/wire.hpp"

namespace hy::esp32 {

namespace {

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

// The firmware has a reader for each (hylink.h, `hy_sensor_*`).
const std::array<SensorType, 3> all_sensors{{
    {"bh1750", "BH1750 light", 0x23, bh1750_addrs, bh1750_fields, bh1750_units},
    {"sht31", "SHT31 temperature, humidity", 0x44, sht31_addrs, sht31_fields, sht31_units},
    {"mpu6050", "MPU-6050 accelerometer, gyroscope", 0x68, mpu6050_addrs, mpu6050_fields,
     mpu6050_units},
}};

std::string_view pull_name(Pull p)
{
    return p == Pull::Up ? "up" : p == Pull::Down ? "down" : "none";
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
    p.pull = pull == "up" ? Pull::Up : pull == "down" ? Pull::Down : Pull::None;
    p.invert = get_or<bool>(j, "invert", false);
    p.debounce_ms = get_or<int>(j, "debounce", 5);
    p.rate_hz = get_or<double>(j, "rate", 50);
    const std::string units = get_or<std::string>(j, "units", "norm");
    p.units = units == "raw" ? Units::Raw : units == "volts" ? Units::Volts : Units::Norm;
    p.pwm_freq = get_or<int>(j, "freq", 5000);
    p.pwm_bits = get_or<int>(j, "bits", 10);
    p.initial = get_or<double>(j, "initial", 0);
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
        break;
    case Mode::Dac:
    case Mode::Servo:
        j["initial"] = p.initial;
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

Config default_config()
{
    Config c;
    PinConfig led;
    led.gpio = 2;
    led.mode = Mode::Out;
    led.name = "led";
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
        if (const auto it = j.find("pins"); it != j.end() && it->is_array())
            for (const json &p : *it) {
                auto pin = parse_pin(p);
                if (!pin)
                    return std::unexpected(pin.error());
                c.pins.push_back(std::move(*pin));
            }
        if (const auto it = j.find("buses"); it != j.end() && it->is_array())
            for (const json &b : *it) {
                BusConfig bus;
                bus.kind = get_or<std::string>(b, "kind", "i2c");
                bus.name = get_or<std::string>(b, "name", bus.kind);
                bus.sda = get_or<int>(b, "sda", 21);
                bus.scl = get_or<int>(b, "scl", 22);
                bus.freq = get_or<int>(b, "freq", 400000);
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
    json j = {
        {"board", c.board}, {"baud", c.baud}, {"pins", json::array()}, {"buses", json::array()}};
    for (const PinConfig &p : c.pins)
        j["pins"].push_back(pin_json(p));
    for (const BusConfig &b : c.buses) {
        json bj = {{"kind", b.kind}, {"name", b.name}, {"sda", b.sda},
                   {"scl", b.scl},   {"freq", b.freq}, {"devices", json::array()}};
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
    std::map<int, std::string> used; // gpio -> by what
    const auto take = [&](int gpio, const std::string &what) {
        if (std::ranges::contains(b->reserved, gpio)) {
            out.push_back(
                std::format("{}: GPIO {} is reserved (the link or the flash)", what, gpio));
            return false;
        }
        if (!b->pin(gpio)) {
            out.push_back(std::format("{}: GPIO {} is not on this board", what, gpio));
            return false;
        }
        if (const auto it = used.find(gpio); it != used.end()) {
            out.push_back(std::format("GPIO {} is used twice: {} and {}", gpio, it->second, what));
            return false;
        }
        used.emplace(gpio, what);
        return true;
    };
    std::set<std::string> names;
    int ledc = 0;
    for (const PinConfig &p : c.pins) {
        if (p.mode == Mode::Off)
            continue;
        const std::string name = port_name(p);
        if (!take(p.gpio, name))
            continue;
        if (!b->pin(p.gpio)->can(p.mode))
            out.push_back(std::format("GPIO {} cannot be `{}`", p.gpio, mode_name(p.mode)));
        if (p.pull != Pull::None && p.mode == Mode::In && !b->pin(p.gpio)->pull)
            out.push_back(std::format("GPIO {} has no internal pull resistor", p.gpio));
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
        }
        if (p.mode == Mode::Pwm || p.mode == Mode::Servo)
            ++ledc;
    }
    if (ledc > 16)
        out.push_back(std::format("{} PWM and servo pins: the ESP32 has 16 LEDC channels", ledc));
    if (c.buses.size() > 2)
        out.push_back("the ESP32 has two I2C controllers: at most two buses");
    for (const BusConfig &bus : c.buses) {
        if (bus.kind != "i2c") {
            out.push_back("unknown bus `" + bus.kind + "`");
            continue;
        }
        take(bus.sda, bus.name + " SDA");
        take(bus.scl, bus.name + " SCL");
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
            out.push_back(std::format("GPIO {} is a strapping pin: {}", p.gpio, caps->note));
    }
    return out;
}

std::string port_name(const PinConfig &p)
{
    if (!p.name.empty())
        return p.name;
    return std::format("{}{}", mode_name(p.mode), p.gpio);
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
        ch.name = port_name(p);
        ch.mode = p.mode;
        ch.pin = static_cast<int>(i);
        out.push_back(std::move(ch));
    }
    for (std::size_t bi = 0; bi < c.buses.size(); ++bi)
        for (std::size_t di = 0; di < c.buses[bi].devices.size(); ++di) {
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
    return out;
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
    return h;
}

std::uint32_t to_wire(const Config &c, const Channel &ch, double v)
{
    if (ch.pin < 0 || !std::isfinite(v))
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
