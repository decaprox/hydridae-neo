// The firmware model of the `esp32` node: config, channels, the wire codec against the board's own
// (hylink.h compiled on the host), the generated project.
#include <algorithm>
#include <array>
#include <deque>
#include <format>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <tuple>
#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/esp32/config.hpp"
#include "hy/esp32/firmware.hpp"
#include "hy/esp32/wire.hpp"
#include "hylink.h"

using namespace hy::esp32;

namespace {

Config sample()
{
    auto c = parse_config(R"({"pins":[
        {"gpio":2,"mode":"out","name":"led"},
        {"gpio":34,"mode":"adc","name":"pot","rate":20},
        {"gpio":4,"mode":"in","pull":"up","invert":true},
        {"gpio":5,"mode":"pwm","bits":8},
        {"gpio":25,"mode":"dac"},
        {"gpio":18,"mode":"servo","initial":90}],
      "buses":[{"kind":"i2c","sda":21,"scl":22,
                "devices":[{"type":"sht31","name":"air"},{"type":"bh1750"}]}]})");
    REQUIRE(c);
    return *c;
}

std::vector<std::uint8_t> board_frame(std::uint8_t type, auto fill)
{
    static std::vector<std::uint8_t> sink;
    sink.clear();
    hylink::Frame f(
        type, [](const std::uint8_t *p, std::size_t n) { sink.insert(sink.end(), p, p + n); });
    fill(f);
    f.flush(true);
    return sink;
}

} // namespace

TEST_CASE("config round trip and channels", "[esp32]")
{
    const Config c = sample();
    REQUIRE(problems(c).empty());
    const auto again = parse_config(to_json(c));
    REQUIRE(again);
    REQUIRE(to_json(*again) == to_json(c));
    REQUIRE(config_hash(*again) == config_hash(c));

    const auto ch = channels(c);
    REQUIRE(ch.size() == 9); // 6 pins, sht31: 2, bh1750: 1
    REQUIRE(ch[0].name == "led");
    REQUIRE(ch[0].output);
    REQUIRE(ch[2].name == "in4");
    REQUIRE(!ch[2].output);
    REQUIRE(ch[6].name == "air.temperature");
    REQUIRE(ch[8].name == "bh1750.lux");
    REQUIRE(ch[8].id == 8);
}

TEST_CASE("config problems", "[esp32]")
{
    Config c = sample();
    const auto pin = [&c](int gpio, Mode m) {
        PinConfig p;
        p.gpio = gpio;
        p.mode = m;
        c.pins.push_back(p);
    };
    pin(34, Mode::Out);
    pin(1, Mode::In);
    pin(21, Mode::In);
    pin(13, Mode::Dac);
    const auto p = problems(c);
    const auto has = [&p](std::string_view s) {
        return std::ranges::any_of(p, [s](const std::string &x) { return x.contains(s); });
    };
    CHECK(has("GPIO 34 is used twice"));
    CHECK(has("GPIO 1 is reserved"));
    CHECK(has("GPIO 21 is used twice"));
    CHECK(has("GPIO 13 cannot be `dac`"));
    CHECK(!parse_config("{\"pins\":[{\"gpio\":2,\"mode\":\"laser\"}]}"));
    CHECK(!warnings(sample()).empty()); // GPIO 2, 5 strap
}

TEST_CASE("values to and from the wire", "[esp32]")
{
    const Config c = sample();
    const auto ch = channels(c);
    CHECK(to_wire(c, ch[0], 1) == 1);
    CHECK(to_wire(c, ch[3], 1.0) == 255); // 8-bit PWM
    CHECK(to_wire(c, ch[3], 2.0) == 255); // clamped
    CHECK(to_wire(c, ch[4], 0.5) == 128); // DAC
    CHECK(to_wire(c, ch[5], 90) == 1500); // servo, us
    CHECK(from_wire(c, ch[1], 4095) == 1.0);
}

TEST_CASE("wire codec round trip", "[esp32][wire]")
{
    wire::Message m;
    m.type = wire::Type::Values;
    m.values = {{0, 0}, {1, 127}, {2, 128}, {3, 4095}, {4, 0xFFFFFFFF}};
    const auto frame = wire::encode(m);
    REQUIRE(frame.back() == 0);
    REQUIRE(std::count(frame.begin(), frame.end(), 0) == 1);
    wire::Deframer d;
    const auto frames = d.push(frame);
    REQUIRE(frames.size() == 1);
    REQUIRE(wire::decode(frames[0]) == m);

    auto bad = frames[0];
    bad[2] ^= 1;
    REQUIRE(!wire::decode(bad));

    wire::Message f;
    f.type = wire::Type::Floats;
    f.floats = {{7, 21.5f}, {8, -3.25f}};
    REQUIRE(wire::decode(d.push(wire::encode(f)).at(0)) == f);
}

TEST_CASE("the board's frames decode on the engine side", "[esp32][wire]")
{
    const auto info = board_frame(hylink::T_INFO, [](hylink::Frame &f) {
        f.u8(hylink::VERSION);
        f.u32(0xDEADBEEF);
        f.u8(9);
    });
    wire::Deframer d;
    std::vector<std::uint8_t> noise{'r', 's', 't', ':', 0x0d, 0x0a, 0, 0x55, 0};
    noise.insert(noise.end(), info.begin(), info.end());
    const auto frames = d.push(noise);
    std::optional<wire::Message> got;
    for (const auto &fr : frames)
        if (auto m = wire::decode(fr))
            got = m;
    REQUIRE(got);
    REQUIRE(got->type == wire::Type::Info);
    REQUIRE(got->info == wire::Info{wire::version, 0xDEADBEEF, 9});

    // many samples: the board splits them into frames that each decode
    const auto many = board_frame(hylink::T_VALUES, [](hylink::Frame &f) {
        for (std::uint32_t i = 0; i < 100; ++i)
            f.sample(static_cast<std::uint8_t>(i), i * 1000);
    });
    std::vector<wire::Sample> all;
    for (const auto &fr : wire::Deframer().push(many)) {
        auto m = wire::decode(fr);
        REQUIRE(m);
        all.insert(all.end(), m->values.begin(), m->values.end());
    }
    REQUIRE(all.size() == 100);
    REQUIRE(all[99] == wire::Sample{99, 99000});
}

TEST_CASE("the engine's frames parse on the board", "[esp32][wire]")
{
    wire::Message m;
    m.type = wire::Type::Set;
    m.values = {{0, 1}, {3, 1023}, {5, 1500}};
    const auto frame = wire::encode(m);
    hylink::Parser p;
    std::vector<std::pair<std::uint8_t, std::uint32_t>> got;
    int frames = 0;
    for (const std::uint8_t b : frame)
        p.feed(b, [&](std::uint8_t type, const std::uint8_t *body, std::size_t n) {
            ++frames;
            REQUIRE(type == hylink::T_SET);
            REQUIRE(hylink::each_sample(
                body, n, [&](std::uint8_t ch, std::uint32_t v) { got.emplace_back(ch, v); }));
        });
    REQUIRE(frames == 1);
    REQUIRE(got ==
            std::vector<std::pair<std::uint8_t, std::uint32_t>>{{0, 1}, {3, 1023}, {5, 1500}});
}

TEST_CASE("the generated project", "[esp32][firmware]")
{
    const Config c = sample();
    const Project p = generate(c);
    CHECK(p.platformio_ini.contains("board = esp32dev"));
    CHECK(p.main_cpp.contains("case 0: digitalWrite(2, v ? HIGH : LOW); break;"));
    CHECK(p.main_cpp.contains("pinMode(4, INPUT_PULLUP);"));
    CHECK(p.main_cpp.contains("hylink::pwm_attach(5, 0, 5000, 8);"));
    CHECK(p.main_cpp.contains("hylink::pwm_attach(18, 1, 50, 16);"));
    CHECK(p.main_cpp.contains("hy_set(5, 1500u);"));
    CHECK(p.main_cpp.contains("Wire.begin(21, 22, 400000);"));
    CHECK(p.main_cpp.contains("{6, 0, hylink::SHT31, 0x44,"));
    CHECK(p.main_cpp.contains("{8, 0, hylink::BH1750, 0x23,"));
    CHECK(p.main_cpp.contains(std::format("0x{:08X}u", config_hash(c))));

    std::ifstream in(HY_HYLINK_PATH);
    std::stringstream ss;
    ss << in.rdbuf();
    CHECK(ss.str() == hylink_source());
}

TEST_CASE("link v2: ping, pong, the boot in INFO; a v1 INFO still decodes (X-45)", "[esp32][wire]")
{
    for (const wire::Type t : {wire::Type::Ping, wire::Type::Pong}) {
        wire::Message m;
        m.type = t;
        const auto frames = wire::Deframer().push(wire::encode(m));
        REQUIRE(frames.size() == 1);
        REQUIRE(wire::decode(frames[0]) == m);
    }
    wire::Message info;
    info.type = wire::Type::Info;
    info.info = {wire::version, 0xDEADBEEF, 9, 0x01020304, 7};
    auto frames = wire::Deframer().push(wire::encode(info));
    REQUIRE(wire::decode(frames.at(0)) == info);
    CHECK(wire::reset_name(info.info.reset) == "brownout");
    // the board's own INFO
    const auto board = board_frame(hylink::T_INFO, [](hylink::Frame &f) {
        f.u8(hylink::VERSION);
        f.u32(0xDEADBEEF);
        f.u8(9);
        f.u32(0x01020304);
        f.u8(7);
    });
    frames = wire::Deframer().push(board);
    REQUIRE(wire::decode(frames.at(0)) == info);
    // version 1: no boot, no reason
    info.info = {1, 0x11223344, 3, 0, 0};
    frames = wire::Deframer().push(wire::encode(info));
    REQUIRE(wire::decode(frames.at(0)) == info);
}

TEST_CASE("the failsafe: config, safe values, the generated function (X-45)", "[esp32]")
{
    auto c = parse_config(R"({"failsafe":3000,"pins":[
        {"gpio":2,"mode":"out","name":"heater","initial":1,"safe":0},
        {"gpio":5,"mode":"pwm","bits":8,"initial":0.5},
        {"gpio":34,"mode":"adc"}],
      "buses":[{"kind":"stepper","name":"x","step":25,"dir":26,"en":27}]})");
    REQUIRE(c);
    REQUIRE(problems(*c).empty());
    REQUIRE(c->failsafe_ms == 3000);
    REQUIRE(c->pins[0].safe == 0.0);
    REQUIRE(!c->pins[1].safe);
    REQUIRE(*parse_config(to_json(*c)) == *c);
    REQUIRE(parse_config("{}")->failsafe_ms == 2000);
    const std::string m = generate(*c).main_cpp;
    const auto f = m.find("static void hy_failsafe()");
    REQUIRE(f != std::string::npos);
    const std::string body = m.substr(f, m.find('}', f) - f);
    CHECK(body.contains("hy_set(0, 0u); // heater")); // its safe value
    CHECK(body.contains("hy_set(1, 128u);"));         // no safe value: the initial one
    CHECK(body.contains("hylink::stepper_halt(steppers[0]); // x"));
    CHECK(m.contains("hy_setup, hy_set, 3000u, hy_failsafe, bridges, bridges_n, co2s, co2s_n};"));
    c->failsafe_ms = 200;
    CHECK(!problems(*c).empty());
    c->failsafe_ms = 0; // off
    CHECK(problems(*c).empty());
}

TEST_CASE("BMP180: the datasheet's example", "[esp32][bmp180]")
{
    // BMP180 datasheet §3.5: AC1..MD, UT 27898, UP 23843, oss 0 -> 15.0 °C, 69964 Pa
    const std::int16_t cal[11] = {408,
                                  -72,
                                  -14383,
                                  static_cast<std::int16_t>(32741),
                                  static_cast<std::int16_t>(32757),
                                  23153,
                                  6190,
                                  4,
                                  -32768,
                                  -8711,
                                  2868};
    float t = 0, p = 0;
    hylink::bmp180_compute(cal, 27898, 23843, 0, t, p);
    CHECK(t == Catch::Approx(15.0f));
    CHECK(p == Catch::Approx(69964.0f));

    // ultra high resolution at any rate: a temperature and a pressure each reading, 31 ms
    CHECK(hylink::BMP180_OSS == 3);
    CHECK(hylink::BMP180_TEMPERATURE_US + hylink::BMP180_PRESSURE_US[hylink::BMP180_OSS] == 31000);

    auto c = parse_config(R"({"pins":[],"buses":[{"kind":"i2c","devices":[{"type":"bmp180"}]}]})");
    REQUIRE(c);
    REQUIRE(problems(*c).empty());
    const auto ch = channels(*c);
    REQUIRE(ch.size() == 3);
    CHECK(ch[0].name == "bmp180.temperature");
    CHECK(ch[1].name == "bmp180.pressure");
    CHECK(ch[2].name == "bmp180.raw"); // the ADC count before the compensation
    CHECK(generate(*c).main_cpp.contains("{0, 0, hylink::BMP180, 0x77,"));
    c->buses[0].devices[0].addr = 0x76;
    CHECK(!problems(*c).empty()); // it has one address only
}

namespace {

/// Runs the board's motion from `pos` towards `target`; the ticks it took and the top speed.
struct Run
{
    std::int32_t pos = 0;
    int ticks = 0;
    float top = 0;
    bool past = false; // stepped beyond the target
};
Run run_motion(std::int32_t target, float vmax, float accel, int max_ticks = 2'000'000)
{
    Run r;
    hylink::Motion m;
    const float dt = 50e-6f;
    for (; r.ticks < max_ticks; ++r.ticks) {
        const int st = hylink::motion_tick(m, target - r.pos, vmax, accel, dt);
        r.pos += st;
        r.top = std::max(r.top, std::abs(m.v));
        if ((target >= 0 && r.pos > target) || (target < 0 && r.pos < target))
            r.past = true;
        if (r.pos == target && m.v == 0)
            break;
    }
    return r;
}

} // namespace

TEST_CASE("stepper motion: ramps, stops on the target", "[esp32][stepper]")
{
    // 2000 steps at 1000 steps/s, 2000 steps/s²: 0.5 s up, 1.5 s at speed, 0.5 s down
    const Run a = run_motion(2000, 1000, 2000);
    CHECK(a.pos == 2000);
    CHECK(!a.past);
    CHECK(a.top == Catch::Approx(1000).margin(1));
    CHECK(a.ticks * 50e-6 == Catch::Approx(2.5).margin(0.1));

    // short: a triangle, never at full speed
    const Run b = run_motion(-100, 1000, 2000);
    CHECK(b.pos == -100);
    CHECK(!b.past);
    CHECK(b.top < 500);

    // no ramps: full speed at once
    const Run c = run_motion(500, 1000, 0);
    CHECK(c.pos == 500);
    CHECK(c.ticks * 50e-6 == Catch::Approx(0.5).margin(0.01));

    // the target moves behind it: it brakes, turns, gets there
    hylink::Motion m;
    std::int32_t pos = 0;
    for (int i = 0; i < 20000; ++i) // 1 s towards +10000
        pos += hylink::motion_tick(m, 10000 - pos, 1000, 2000, 50e-6f);
    REQUIRE(pos > 500);
    int ticks = 0;
    while ((pos != 0 || m.v != 0) && ticks++ < 1'000'000)
        pos += hylink::motion_tick(m, 0 - pos, 1000, 2000, 50e-6f);
    CHECK(pos == 0);
}

TEST_CASE("a stepper bus: config, channels, wire, project", "[esp32][stepper]")
{
    auto c = parse_config(R"({"pins":[{"gpio":2,"mode":"out","name":"led"}],
      "buses":[{"kind":"stepper","name":"x","step":25,"dir":26,"en":27,"home":34,
                "home_pull":"none","speed":800,"accel":0},
               {"kind":"i2c","sda":21,"scl":22,"devices":[{"type":"bh1750"}]}]})");
    REQUIRE(c);
    INFO(problems(*c).size());
    REQUIRE(problems(*c).empty());
    const auto again = parse_config(to_json(*c));
    REQUIRE(again);
    CHECK(*again == *c);

    const auto ch = channels(*c);
    REQUIRE(ch.size() == 1 + 6 + 1);
    CHECK(ch[1].name == "x.target");
    CHECK(ch[1].output);
    CHECK(ch[3].name == "x.enable");
    CHECK(ch[4].name == "x.zero");
    CHECK(ch[5].name == "x.position");
    CHECK(!ch[5].output);
    CHECK(ch[6].name == "x.home");
    CHECK(ch[7].name == "bh1750.lux");

    CHECK(to_wire(*c, ch[1], -5) == 0xFFFFFFFBu);
    CHECK(from_wire(*c, ch[5], 0xFFFFFFFBu) == -5);
    CHECK(to_wire(*c, ch[2], 1e9) == static_cast<std::uint32_t>(max_step_rate));

    const Project p = generate(*c);
    CHECK(p.main_cpp.contains("{25, 26, 27, 34, false, false, true, 5,"));
    CHECK(p.main_cpp.contains("case 1: steppers[0].target = (int32_t)v; break;"));
    CHECK(p.main_cpp.contains("case 3: hylink::stepper_enable(steppers[0], v != 0); break;"));
    CHECK(p.main_cpp.contains("hylink::stepper_begin(steppers[0]);"));
    CHECK(p.main_cpp.contains("pinMode(34, INPUT);"));
    CHECK(p.main_cpp.contains("{6, 34, true, 5, 0, 0, 0}"));   // the home switch as an input
    CHECK(p.main_cpp.contains("Wire.begin(21, 22, 400000);")); // the first I2C bus: Wire
    CHECK(p.main_cpp.contains("{7, 0, hylink::BH1750, 0x23,"));

    // the home switch wants a pull the pin does not have; STEP cannot be input only
    c->buses[0].home_pull = Pull::Up;
    CHECK(std::ranges::any_of(problems(*c), [](auto &s) { return s.contains("pull"); }));
    c->buses[0].home_pull = Pull::None;
    c->buses[0].step = 35;
    CHECK(std::ranges::any_of(problems(*c), [](auto &s) { return s.contains("input only"); }));
    c->buses[0].step = 2; // the LED's
    CHECK(std::ranges::any_of(problems(*c), [](auto &s) { return s.contains("twice"); }));
}

// ---------------------------------------------------------------------------- the Black Pill

TEST_CASE("Black Pill: the board, its default, a config's problems", "[esp32][blackpill]")
{
    const Board *b = board("blackpill_f411ce");
    REQUIRE(b);
    CHECK(b->family == Family::Stm32);
    CHECK(board_of_node("blackpill") == b);
    CHECK(is_firmware_node("esp32"));
    CHECK(!is_firmware_node("serial"));
    CHECK(b->pin_name(45) == "PC13");
    CHECK(b->code_pin(16) == "PB0");
    CHECK(b->i2c_controller(23, 22) == 1); // PB7, PB6
    CHECK(b->i2c_controller(19, 26) == 2); // PB3, PB10
    CHECK(b->i2c_controller(20, 8) == 3);  // PB4, PA8
    CHECK(b->i2c_controller(23, 26) == 0); // PB7 and PB10: two controllers
    CHECK(!b->pin(11));                    // PA11: USB
    CHECK(b->pin(16)->can(Mode::Adc));     // PB0
    CHECK(!b->pin(16)->can(Mode::Pwm));    // only TIM1's complementary output
    CHECK(!b->pin(0)->can(Mode::Dac));

    const Config d = default_config("blackpill_f411ce");
    REQUIRE(problems(d).empty());
    REQUIRE(d.pins.size() == 1);
    CHECK(d.pins[0].gpio == 45);
    CHECK(d.pins[0].invert); // the LED is lit low
    CHECK(upload_of(d) == "dfu");
    CHECK(!to_json(d).contains("upload")); // the default is left out
    CHECK(upload_of(default_config()).empty());

    auto c = parse_config(R"({"board":"blackpill_f411ce","pins":[
        {"gpio":0,"mode":"pwm","freq":1000},
        {"gpio":5,"mode":"pwm","freq":1000},
        {"gpio":1,"mode":"servo"},
        {"gpio":11,"mode":"out"},
        {"gpio":4,"mode":"touch"}],
      "buses":[{"kind":"i2c","sda":23,"scl":26},
               {"kind":"i2c","name":"b","sda":9,"scl":24}],
      "upload":"serial"})");
    REQUIRE(c);
    const auto p = problems(*c);
    const auto has = [&p](std::string_view s) {
        return std::ranges::any_of(p, [s](const std::string &x) { return x.contains(s); });
    };
    CHECK(has("pwm_pa0 and pwm_pa5 are on one timer channel (TIM2 CH1)"));
    CHECK(has("are on one timer (TIM2): one frequency")); // the servo's 50 Hz
    CHECK(has("PA11 is reserved (the link to the engine)"));
    CHECK(has("PA4 cannot be `touch`"));
    CHECK(has("SDA PB7 and SCL PB10 are not the pins of one I2C controller"));
    CHECK(has("is not flashed by `serial`"));
    CHECK(channels(*c)[0].name == "pwm_pa0");
}

TEST_CASE("Black Pill: the pins of an I2C controller", "[esp32][blackpill]")
{
    Config c = default_config("blackpill_f411ce");
    CHECK(i2c_pins_for(c, 1) == std::pair{23, 22}); // PB7, PB6: the usual
    CHECK(i2c_pins_for(c, 2) == std::pair{19, 26}); // PB3, PB10
    CHECK(i2c_pins_for(c, 3) == std::pair{20, 8});  // PB4, PA8
    CHECK(!i2c_pins_for(c, 4));
    CHECK(i2c_pins_for(default_config(), 1) == std::pair{21, 22}); // the ESP32: any, usual first
    CHECK(!i2c_pins_for(default_config(), 3));                     // it has two
    PinConfig in;
    in.gpio = 23; // PB7 taken: I2C1 on PB9 and PB6
    in.mode = Mode::In;
    c.pins.push_back(in);
    CHECK(i2c_pins_for(c, 1) == std::pair{25, 22});
    BusConfig bus;
    bus.sda = 25;
    bus.scl = 22;
    c.buses.push_back(bus);
    CHECK(i2c_controller_of(c, 0) == 1);
    CHECK(i2c_pins_for(c, 1, 0) == std::pair{25, 22}); // its own pins are free to it
    CHECK(!i2c_pins_for(c, 1));                        // otherwise none: PB7 and PB9 are taken
}

TEST_CASE("Black Pill: the generated project", "[esp32][blackpill][firmware]")
{
    auto c = parse_config(R"({"board":"blackpill_f411ce","upload":"stlink","pins":[
        {"gpio":45,"mode":"out","name":"led","invert":true},
        {"gpio":0,"mode":"in","pull":"up"},
        {"gpio":1,"mode":"adc","units":"volts"},
        {"gpio":6,"mode":"servo","initial":90}],
      "buses":[{"kind":"i2c","sda":23,"scl":22,"devices":[{"type":"bmp180"}]},
               {"kind":"i2c","name":"i2c3","sda":20,"scl":8,"freq":100000},
               {"kind":"stepper","name":"x","step":24,"dir":25,"home":30}]})");
    REQUIRE(c);
    REQUIRE(problems(*c).empty());
    const Project p = generate(*c);
    CHECK(p.platformio_ini.contains("platform = ststm32"));
    CHECK(p.platformio_ini.contains("board = blackpill_f411ce"));
    CHECK(p.platformio_ini.contains("upload_protocol = stlink"));
    CHECK(p.platformio_ini.contains("-DPIO_FRAMEWORK_ARDUINO_ENABLE_CDC -DUSBCON"));
    const std::string &m = p.main_cpp;
    CHECK(m.contains("from a `blackpill` node"));
    CHECK(m.contains("case 0: digitalWrite(PC13, v ? HIGH : LOW); break;"));
    CHECK(m.contains("pinMode(PA0, INPUT_PULLUP);"));
    CHECK(!m.contains("analogSetPinAttenuation"));
    CHECK(m.contains("{2, PA1, "));
    CHECK(m.contains("hylink::pwm_attach(PA6, 0, 50, 16);"));
    CHECK(m.contains("static TwoWire hy_wire0(PB7, PB6); // i2c"));
    CHECK(m.contains("static TwoWire hy_wire1(PB4, PA8); // i2c3"));
    CHECK(m.contains("hylink::wires[1] = &hy_wire1;"));
    CHECK(m.contains("hy_wire1.setClock(100000);"));
    CHECK(!m.contains("Wire.begin("));
    CHECK(m.contains("pinMode(PB14, INPUT_PULLUP);")); // the home switch
    CHECK(m.contains("{PB8, PB9, hylink::NO_PIN, PB14,"));
}

// ---------------------------------------------------------------------------- the ESP32-S3

TEST_CASE("ESP32-S3: the board, the link's two ways, problems", "[esp32][s3]")
{
    const Board *b = board("esp32-s3-devkitc-1");
    REQUIRE(b);
    CHECK(board_of_node("esp32s3") == b);
    CHECK(b->family == Family::Esp32);
    CHECK(b->pin_name(48) == "GPIO 48");
    CHECK(!b->pin(22)); // 22–25 do not exist
    CHECK(!b->pin(26)); // the flash
    CHECK(b->pin(11)->adc == 2);
    CHECK(b->pin(14)->touch == 14);
    CHECK(!b->pin(25));
    CHECK(!b->pin(17)->can(Mode::Dac)); // no DAC on the S3

    const Config d = default_config("esp32-s3-devkitc-1");
    CHECK(d.pins.empty()); // its LED is an RGB one
    CHECK(problems(d).empty());
    CHECK(link_of(d) == "usb");
    CHECK(std::ranges::equal(link_pins(d), std::array{19, 20}));
    CHECK(!to_json(d).contains("link"));
    CHECK(link_of(default_config()).empty());
    CHECK(std::ranges::equal(link_pins(default_config()), std::array{1, 3}));

    auto c = parse_config(R"({"board":"esp32-s3-devkitc-1","pins":[
        {"gpio":19,"mode":"in"},{"gpio":43,"mode":"out"},{"gpio":4,"mode":"touch"},
        {"gpio":12,"mode":"adc"},{"gpio":35,"mode":"in"},{"gpio":17,"mode":"dac"},
        {"gpio":1,"mode":"pwm"},{"gpio":2,"mode":"pwm"},{"gpio":5,"mode":"pwm"},
        {"gpio":6,"mode":"pwm"},{"gpio":7,"mode":"pwm"},{"gpio":15,"mode":"pwm"},
        {"gpio":16,"mode":"pwm"},{"gpio":18,"mode":"servo"},{"gpio":21,"mode":"servo"}]})");
    REQUIRE(c);
    auto p = problems(*c);
    const auto has = [&p](std::string_view s) {
        return std::ranges::any_of(p, [s](const std::string &x) { return x.contains(s); });
    };
    CHECK(has("GPIO 19 is reserved (the link to the engine)"));
    CHECK(!has("GPIO 43"));
    CHECK(has("GPIO 17 cannot be `dac`"));
    CHECK(has("9 PWM and servo pins: the ESP32-S3-WROOM-1 has 8 LEDC channels"));
    CHECK(std::ranges::any_of(warnings(*c), [](const std::string &w) {
        return w.contains("GPIO 35: used by the octal PSRAM");
    }));
    c->link = "uart"; // now UART0 is the link and USB's pins are free
    p = problems(*c);
    CHECK(!has("GPIO 19"));
    CHECK(has("GPIO 43 is reserved (the link to the engine)"));
    c->link = "wifi";
    p = problems(*c);
    CHECK(has("has no link `wifi`"));
}

TEST_CASE("ESP32-S3: the generated project", "[esp32][s3][firmware]")
{
    auto c = parse_config(R"({"board":"esp32-s3-devkitc-1","pins":[
        {"gpio":4,"mode":"touch"},{"gpio":5,"mode":"adc"},{"gpio":6,"mode":"servo"}],
      "buses":[{"kind":"i2c","sda":8,"scl":9,"devices":[{"type":"bh1750"}]}]})");
    REQUIRE(c);
    REQUIRE(problems(*c).empty());
    Project p = generate(*c);
    CHECK(p.platformio_ini.contains("from an `esp32s3` node"));
    CHECK(p.platformio_ini.contains("board = esp32-s3-devkitc-1"));
    CHECK(p.platformio_ini.contains("-DARDUINO_USB_CDC_ON_BOOT=1"));
    CHECK(p.main_cpp.contains("Wire.begin(8, 9, 400000);"));
    CHECK(p.main_cpp.contains("analogSetPinAttenuation(5, ADC_11db);"));
    c->link = "uart";
    p = generate(*c);
    CHECK(p.platformio_ini.contains("-DARDUINO_USB_CDC_ON_BOOT=0"));
    CHECK(!generate(default_config()).platformio_ini.contains("CDC_ON_BOOT"));
}

TEST_CASE("ESP32 / S3: a bus's I2C controller, Wire or Wire1", "[esp32][s3][i2c]")
{
    auto c = parse_config(R"({"board":"esp32-s3-devkitc-1","buses":[
        {"kind":"i2c","name":"a","sda":8,"scl":9},
        {"kind":"i2c","name":"b","sda":17,"scl":18}]})");
    REQUIRE(c);
    CHECK(i2c_controllers(*c) == std::vector<int>{1, 2}); // in order, as before
    CHECK(!to_json(*c).contains("controller"));           // and the hash stays
    std::string m = generate(*c).main_cpp;
    CHECK(m.contains("Wire.begin(8, 9, 400000); // a"));
    CHECK(m.contains("Wire1.begin(17, 18, 400000); // b"));

    c->buses[0].controller = 1; // a on I2C1: b gets I2C0
    CHECK(i2c_controllers(*c) == std::vector<int>{2, 1});
    CHECK(problems(*c).empty());
    CHECK(to_json(*c).contains("\"controller\":1"));
    m = generate(*c).main_cpp;
    CHECK(m.contains("Wire1.begin(8, 9, 400000); // a"));
    CHECK(m.contains("Wire.begin(17, 18, 400000); // b"));
    REQUIRE(parse_config(to_json(*c))->buses[0].controller == 1);

    c->buses[1].controller = 1; // both on I2C1
    auto p = problems(*c);
    CHECK(std::ranges::any_of(
        p, [](const std::string &x) { return x == "a and b are both on I2C1"; }));
    c->buses[1].controller = 2;
    p = problems(*c);
    CHECK(std::ranges::any_of(p, [](const std::string &x) {
        return x.contains("b: the ESP32-S3-WROOM-1 has no I2C2 (I2C0…I2C1)");
    }));
    CHECK(board("esp32dev")->i2c_name(1) == "I2C0");
    CHECK(board("blackpill_f411ce")->i2c_name(1) == "I2C1");

    // free pins for a new bus: the usual pair, then two free ones in a row
    Config s3 = default_config("esp32-s3-devkitc-1");
    CHECK(i2c_pins_for(s3, 2) == std::pair{8, 9});
    s3.buses.push_back(*c->buses.begin());
    const auto next = i2c_pins_for(s3, 2);
    REQUIRE(next);
    CHECK(next->first != 8);
    CHECK(next->first != 0); // not a strapping pin
}

TEST_CASE("bridge ADC: an HX711-kind chip on DOUT and SCK", "[esp32][hx711]")
{
    auto c = parse_config(R"({"board":"esp32dev","buses":[{"kind":"hx711","name":"pressure",
        "chip":"tm7711","dout":34,"sck":33,"pulses":27,"rate":40,"offset":100,"scale":0.5,
        "unit":"kPa"}]})");
    REQUIRE(c);
    CHECK(problems(*c).empty());
    const BusConfig &b = c->buses[0];
    CHECK(b.dout == 34);
    CHECK(b.sck == 33);
    CHECK(b.pulses == 27);
    CHECK(bus_pins(b) == std::vector<int>{34, 33});
    REQUIRE(parse_config(to_json(*c)) == c);

    const auto ch = channels(*c);
    REQUIRE(ch.size() == 2);
    CHECK(ch[0].name == "pressure.value");
    CHECK(!ch[0].output);
    CHECK(ch[0].bridge == BridgePort::Value);
    CHECK(ch[1].name == "pressure.tare");
    CHECK(ch[1].output);
    // the signed 24-bit count less the offset, scaled
    CHECK(from_wire(*c, ch[0], 300) == 100.0);
    CHECK(from_wire(*c, ch[0], static_cast<std::uint32_t>(-100)) == -100.0);
    CHECK(to_wire(*c, ch[1], 0) == 1);

    const Project p = generate(*c);
    CHECK(p.main_cpp.contains("static hylink::Bridge bridges[] = {"));
    CHECK(p.main_cpp.contains("{0, 34, 33, 27, 25000, 0, 0, false, false, 0, 0, 0, 0, -1}"));
    CHECK(p.main_cpp.contains("case 1: bridges[0].tare_next = true; break; // pressure.tare"));
    CHECK(p.main_cpp.contains("hylink::bridge_begin(bridges[0]); // pressure"));
    CHECK(p.main_cpp.contains("hy_failsafe, bridges, bridges_n, co2s, co2s_n};"));
    CHECK(generate(default_config()).main_cpp.contains("static hylink::Bridge bridges[1];"));

    const auto has = [&c](std::string_view s) {
        return std::ranges::any_of(problems(*c),
                                   [s](const std::string &x) { return x.contains(s); });
    };
    c->buses[0].sck = 34; // input only, and twice
    CHECK(has("GPIO 34 is used twice"));
    c->buses[0].dout = 35;
    CHECK(has("pressure SCK: GPIO 34 is input only"));
    c->buses[0].sck = 33;
    c->buses[0].pulses = 28;
    CHECK(has("28 pulses: 25, 26 or 27"));
    c->buses[0].pulses = 25;
    c->buses[0].rate_hz = 80; // the TM7711 makes 40 at most
    CHECK(has("rate 80 Hz is out of (0, 40]"));
    c->buses[0].chip = "hx711";
    CHECK(problems(*c).empty());
    c->buses[0].chip = "ads1232";
    CHECK(has("unknown chip `ads1232`"));
    c->buses[0].chip = "hx711";
    c->buses[0].scale = 0;
    CHECK(has("a scale other than 0"));
    // its pins are not given to a new I2C bus
    Config s3 = default_config("esp32-s3-devkitc-1");
    BusConfig hx;
    hx.kind = "hx711";
    hx.dout = 8;
    hx.sck = 9;
    s3.buses.push_back(hx);
    const auto i2c = i2c_pins_for(s3, 1);
    REQUIRE(i2c);
    CHECK(i2c->first != 8);
    CHECK(i2c->second != 9);
}

TEST_CASE("MH-Z19B: the frames", "[esp32][mhz19]")
{
    using Frame = std::array<std::uint8_t, hylink::MHZ19_FRAME>;
    const auto command = [](std::uint8_t cmd, std::uint8_t first = 0, std::uint16_t last = 0) {
        Frame f{};
        hylink::mhz19_command(f.data(), cmd, first, last);
        return f;
    };
    // the datasheet's
    CHECK(command(hylink::MHZ19_READ) == Frame{0xFF, 1, 0x86, 0, 0, 0, 0, 0, 0x79});
    CHECK(command(hylink::MHZ19_ZERO) == Frame{0xFF, 1, 0x87, 0, 0, 0, 0, 0, 0x78});
    CHECK(command(hylink::MHZ19_ABC, 0xA0) == Frame{0xFF, 1, 0x79, 0xA0, 0, 0, 0, 0, 0xE6});
    CHECK(command(hylink::MHZ19_ABC) == Frame{0xFF, 1, 0x79, 0, 0, 0, 0, 0, 0x86});
    CHECK(command(hylink::MHZ19_RANGE, 0, 2000) == Frame{0xFF, 1, 0x99, 0, 0, 0, 0x07, 0xD0, 0x8F});

    Frame good{0xFF, 0x86, 0x02, 0xFF, 65, 0, 0, 0, 0}; // 767 ppm, 25 °C, an 0xFF inside
    good[8] = hylink::mhz19_checksum(good.data());
    hylink::Mhz19Reply r{};
    const auto feed = [&r](std::span<const std::uint8_t> bytes) {
        int n = 0;
        for (const std::uint8_t b : bytes)
            n += r.feed(b);
        return n;
    };
    CHECK(feed(good) == 1);
    CHECK(r.co2() == 767);
    CHECK(r.temperature() == 25);
    // noise, a broken frame and a cut one before a good one: only the good one is taken
    CHECK(feed(std::array<std::uint8_t, 4>{0x00, 0xFF, 0x12, 0xFF}) == 0);
    CHECK(feed(good) == 1);
    Frame bad = good;
    bad[3] ^= 1;
    CHECK(feed(bad) == 0);
    CHECK(feed(good) == 1);
    CHECK(feed(std::span(good).first(5)) == 0);
    CHECK(feed(good) == 1);
    CHECK(r.co2() == 767);
}

TEST_CASE("MH-Z19B: config, channels, project", "[esp32][mhz19]")
{
    auto c =
        parse_config(R"({"board":"esp32dev","buses":[{"kind":"uart","name":"uart1","tx":25,"rx":34,
        "devices":[{"type":"mhz19b","name":"air","range":2000,"abc":false,"rate":0.5}]}]})");
    REQUIRE(c);
    CHECK(problems(*c).empty());
    CHECK(bus_pins(c->buses[0]) == std::vector<int>{25, 34});
    REQUIRE(parse_config(to_json(*c)) == c);

    const auto ch = channels(*c);
    REQUIRE(ch.size() == 4);
    CHECK(ch[0].name == "air.co2");
    CHECK(ch[1].name == "air.temperature");
    CHECK(ch[2].name == "air.ready");
    CHECK(ch[3].name == "air.calibrate");
    CHECK((!ch[0].output && !ch[1].output && !ch[2].output && ch[3].output));
    CHECK(ch[1].field == 1);
    CHECK((!is_flag(*c, ch[0]) && is_flag(*c, ch[2]) && !is_flag(*c, ch[3])));
    CHECK(ch[3].command == 0);
    CHECK(to_wire(*c, ch[3], 0) == 1);

    const Project p = generate(*c);
    CHECK(p.main_cpp.contains("static hylink::Sensor sensors[1];")); // not an I2C one
    CHECK(p.main_cpp.contains("{&Serial1, 0, 1, 2, 1, 2000, false, 2000},"));
    CHECK(p.main_cpp.contains("Serial1.begin(9600, SERIAL_8N1, 34, 25); // uart1"));
    CHECK(p.main_cpp.contains("case 3: co2s[0].calibrate = true; break; // air.calibrate"));
    CHECK(generate(default_config()).main_cpp.contains("static hylink::Mhz19 co2s[1];"));

    const auto has = [&c](std::string_view s) {
        return std::ranges::any_of(problems(*c),
                                   [s](const std::string &x) { return x.contains(s); });
    };
    c->buses[0].tx = 34;
    c->buses[0].rx = 26;
    CHECK(has("uart1 TX: GPIO 34 is input only"));
    c->buses[0].tx = -1;
    CHECK(has("uart1 TX: no pin"));
    c->buses[0].tx = 25;
    c->buses[0].devices[0].range = 3000;
    CHECK(has("range 3000 ppm"));
    c->buses[0].devices[0].range = 5000;
    c->buses[0].devices[0].rate_hz = 2;
    CHECK(has("rate 2 Hz"));
    c->buses[0].devices[0].rate_hz = 1;
    CHECK(problems(*c).empty());
    c->buses[0].devices[0].type = "bh1750"; // an I2C one
    CHECK(has("unknown UART sensor `bh1750`"));
    c->buses[0].devices[0].type = "mhz19b";
    c->buses[0].devices.push_back(c->buses[0].devices[0]);
    CHECK(has("one sensor on a UART"));
    c->buses[0].devices.pop_back();
    // with no sensor: valid, its pins taken, nothing started; the type's rate by default
    const auto bare = parse_config(R"({"buses":[{"kind":"uart","tx":25,"rx":26}]})");
    REQUIRE(bare);
    CHECK(problems(*bare).empty());
    CHECK(channels(*bare).empty());
    CHECK(!generate(*bare).main_cpp.contains("Serial1.begin"));
    CHECK(parse_config(R"({"buses":[{"kind":"uart","devices":[{"type":"mhz19b"}]}]})")
              ->buses[0]
              .devices[0]
              .rate_hz == 0.2);

    // UART1, UART2, and no third
    for (int i = 0; i < 2; ++i) {
        const auto pins = uart_pins_for(*c);
        CHECK(pins.has_value() == (i == 0));
        BusConfig bus = c->buses[0];
        bus.name = std::format("uart{}", i + 2);
        bus.devices[0].name = std::format("air{}", i + 1);
        bus.tx = pins ? pins->first : 32;
        bus.rx = pins ? pins->second : 33;
        c->buses.push_back(bus);
        CHECK(problems(*c).empty() == (i == 0));
    }
    CHECK(uart_controllers(*c) == std::vector<int>{1, 2, 0});
    CHECK(has("has 2 UARTs"));
}

TEST_CASE("MH-Z19B: the UART's pins on the Black Pill and the Pico 2",
          "[esp32][mhz19][blackpill][pico2]")
{
    Config c = default_config("blackpill_f411ce");
    BusConfig bus;
    bus.kind = "uart";
    bus.name = "air";
    bus.devices.push_back({.type = "mhz19b", .name = "air", .rate_hz = 0.2});
    REQUIRE(uart_pins_for(c) == std::pair{9, 10}); // USART1: PA9, PA10
    std::tie(bus.tx, bus.rx) = *uart_pins_for(c);
    c.buses.push_back(bus);
    REQUIRE(uart_pins_for(c) == std::pair{2, 3}); // USART2: PA2, PA3
    bus.name = "air1";
    bus.devices[0].name = "air1";
    std::tie(bus.tx, bus.rx) = *uart_pins_for(c);
    c.buses.push_back(bus);
    CHECK(problems(c).empty());
    CHECK(!uart_pins_for(c));
    const std::string m = generate(c).main_cpp;
    CHECK(m.contains("static hylink::PinUart hy_uart0(PA10, PA9); // air"));
    CHECK(m.contains("hy_uart1.begin(9600); // air1"));
    const auto has = [&c](std::string_view s) {
        return std::ranges::any_of(problems(c),
                                   [s](const std::string &x) { return x.contains(s); });
    };
    c.buses[1].rx = 16 + 7; // PB7: USART1's
    CHECK(has("TX PA2 and RX PB7 are not the pins of one UART"));
    c.buses[1].tx = 16 + 6;
    CHECK(has("air and air1 are both on USART1"));

    Config p = default_config("rpipico2");
    REQUIRE(uart_pins_for(p) == std::pair{0, 1});
    bus.name = "air";
    bus.devices[0].name = "air";
    bus.tx = 8;
    bus.rx = 9;
    p.buses.push_back(bus);
    CHECK(problems(p).empty());
    CHECK(board("rpipico2")->uart_name(uart_controllers(p)[0]) == "UART1");
    CHECK(uart_pins_for(p) == std::pair{0, 1});
    const std::string pm = generate(p).main_cpp;
    CHECK(pm.contains("Serial2.setTX(8); // air"));
    CHECK(pm.contains("{&Serial2, 1, 2, 3, 1, 5000, true, 5000},"));
}

// ---------------------------------------------------------------------------- the Pico 2

TEST_CASE("Pico 2: the board, its default, a config's problems", "[esp32][pico2]")
{
    const Board *b = board("rpipico2");
    REQUIRE(b);
    CHECK(b->family == Family::Rp2);
    CHECK(board_of_node("pico2") == b);
    CHECK(b->on_headers());
    CHECK(b->pin_name(25) == "GP25");
    CHECK(b->code_pin(25) == "25");
    CHECK(b->i2c_controller(4, 5) == 1);   // I2C0
    CHECK(b->i2c_controller(26, 27) == 2); // I2C1
    CHECK(b->i2c_controller(4, 3) == 0);   // SDA of I2C0, SCL of I2C1
    CHECK(b->i2c_name(1) == "I2C0");
    CHECK(!b->pin(23)); // the SMPS mode, on no header
    CHECK(!b->pin(29));
    CHECK(b->pin(26)->can(Mode::Adc));
    CHECK(!b->pin(22)->can(Mode::Adc));
    CHECK(!b->pin(0)->can(Mode::Touch));
    CHECK(!b->pin(0)->can(Mode::Dac));
    CHECK(b->pwm_name(*b->pin(3)) == "PWM slice 1 B");
    CHECK(b->pwm_name(*b->pin(18)) == "PWM slice 1 A"); // n and n + 16: one slice
    CHECK(board("blackpill_f411ce")->pwm_name(*board("blackpill_f411ce")->pin(0)) == "TIM2 CH1");

    const Config d = default_config("rpipico2");
    REQUIRE(problems(d).empty());
    REQUIRE(d.pins.size() == 1);
    CHECK(d.pins[0].gpio == 25);
    CHECK(!d.pins[0].invert);
    CHECK(upload_of(d) == "picotool");
    CHECK(link_of(d).empty());
    CHECK(link_pins(d).empty());

    auto c = parse_config(R"({"board":"rpipico2","pins":[
        {"gpio":0,"mode":"pwm","freq":1000},
        {"gpio":16,"mode":"pwm","freq":1000},
        {"gpio":1,"mode":"servo"},
        {"gpio":2,"mode":"pwm","freq":10000,"bits":16},
        {"gpio":6,"mode":"pwm","freq":100000,"bits":10},
        {"gpio":7,"mode":"touch"},
        {"gpio":8,"mode":"dac"},
        {"gpio":9,"mode":"in","pull":"down"}],
      "buses":[{"kind":"i2c","sda":4,"scl":3},
               {"kind":"i2c","name":"b","sda":12,"scl":13},
               {"kind":"i2c","name":"c","sda":20,"scl":21}],
      "upload":"dfu"})");
    REQUIRE(c);
    const auto p = problems(*c);
    const auto has = [&p](std::string_view s) {
        return std::ranges::any_of(p, [s](const std::string &x) { return x.contains(s); });
    };
    CHECK(has("pwm0 and pwm16 are on one timer channel (PWM slice 0 A)"));
    CHECK(has("are on one timer (PWM slice 0): one frequency")); // the servo's 50 Hz
    CHECK(has("pwm2: at 16 bits the PWM is 9..2288 Hz"));
    CHECK(!has("pwm6")); // 100 kHz at 10 bits: 102 MHz of 150
    CHECK(has("GP7 cannot be `touch`"));
    CHECK(has("GP8 cannot be `dac`"));
    CHECK(has("SDA GP4 and SCL GP3 are not the pins of one I2C controller"));
    CHECK(has("b and c are both on I2C0"));
    CHECK(has("the Raspberry Pi Pico 2 has 2 I2C controllers"));
    CHECK(has("is not flashed by `dfu`"));
    CHECK(std::ranges::any_of(warnings(*c), [](const std::string &w) {
        return w.contains("GP9: the internal pull-down") && w.contains("E9");
    }));
}

TEST_CASE("Pico 2: the pins of an I2C controller", "[esp32][pico2]")
{
    Config c = default_config("rpipico2");
    CHECK(i2c_pins_for(c, 1) == std::pair{4, 5}); // the usual
    CHECK(i2c_pins_for(c, 2) == std::pair{2, 3}); // I2C1's first
    CHECK(!i2c_pins_for(c, 3));
}

TEST_CASE("Pico 2: the generated project", "[esp32][pico2][firmware]")
{
    auto c = parse_config(R"({"board":"rpipico2","pins":[
        {"gpio":25,"mode":"out","name":"led"},
        {"gpio":2,"mode":"in","pull":"up"},
        {"gpio":26,"mode":"adc","units":"volts"},
        {"gpio":6,"mode":"servo","initial":90}],
      "buses":[{"kind":"i2c","sda":4,"scl":5,"devices":[{"type":"bh1750"}]},
               {"kind":"i2c","name":"i2c1","sda":18,"scl":19,"freq":100000},
               {"kind":"hx711","name":"pressure","chip":"tm7711","dout":14,"sck":15,
                "pulses":27,"rate":40}]})");
    REQUIRE(c);
    REQUIRE(problems(*c).empty());
    const Project p = generate(*c);
    CHECK(p.platformio_ini.contains("from a `pico2` node"));
    CHECK(p.platformio_ini.contains(
        "platform = https://github.com/maxgerhardt/platform-raspberrypi.git"));
    CHECK(p.platformio_ini.contains("board = rpipico2"));
    CHECK(p.platformio_ini.contains("board_build.core = earlephilhower"));
    CHECK(p.platformio_ini.contains("upload_protocol = picotool"));
    const std::string &m = p.main_cpp;
    CHECK(m.contains("from a `pico2` node"));
    CHECK(m.contains("case 0: digitalWrite(25, v ? HIGH : LOW); break;"));
    CHECK(m.contains("pinMode(2, INPUT_PULLUP);"));
    CHECK(!m.contains("analogSetPinAttenuation"));
    CHECK(m.contains("{2, 26, "));
    CHECK(m.contains("hylink::pwm_attach(6, 0, 50, 16);"));
    CHECK(m.contains("Wire.setSDA(4); // i2c"));
    CHECK(m.contains("Wire.setSCL(5);"));
    CHECK(m.contains("Wire1.setSDA(18); // i2c1"));
    CHECK(m.contains("Wire1.setClock(100000);"));
    CHECK(!m.contains("TwoWire hy_wire"));
    CHECK(m.contains("{5, 14, 15, 27, 25000, 0, 0, false, false, 0, 0, 0, 0, -1}"));
}

namespace {

/// A model of one PIO state machine running hylink's bridge program (its instructions only), on
/// a model of an HX711-kind chip: DOUT low says a reading is there, each SCK rising edge puts the
/// next bit on DOUT (MSB first), the pulses after the 24th pick the next input, then DOUT is high.
struct BridgeRun
{
    std::vector<std::uint32_t> pushed;
    int pulses = 0;                      // SCK rising edges a reading
    int high_max = 0, low_min = 1 << 30; // SCK, in state machine cycles
};

BridgeRun run_bridge_program(std::uint32_t value, int extra_minus_one, int readings)
{
    BridgeRun r;
    const auto &code = hylink::bridge_pio_code;
    const int n = static_cast<int>(std::size(code));
    std::uint32_t x = static_cast<std::uint32_t>(extra_minus_one), y = 0, isr = 0;
    const std::uint32_t osr = x; // pio_sm_exec(set x, n); pio_sm_exec(mov osr, x)
    int pc = 0;
    bool sck = false, dout = false;  // a reading is there
    int bit = 0, edges = 0, run = 0; // the chip's
    for (long cycle = 0; cycle < 100000 && static_cast<int>(r.pushed.size()) < readings;) {
        const std::uint16_t ins = code[pc];
        const bool side = ins & 0x1000;
        const int delay = (ins >> 8) & 0xF;
        // the side-set at the start of the instruction: the chip sees the edge
        const auto clock = [&](bool level) {
            if (level == sck) {
                ++run;
                return;
            }
            if (sck)
                r.high_max = std::max(r.high_max, run);
            else if (cycle > 0)
                r.low_min = std::min(r.low_min, run);
            sck = level;
            run = 1;
            if (!level)
                return;
            ++edges;
            if (bit < 24)
                dout = (value >> (23 - bit++)) & 1u;
            else
                dout = true; // the 25th pulse and after: high until the next conversion
        };
        clock(side);
        int next = pc + 1;
        bool stall = false;
        switch (ins >> 13) {
        case 0: { // jmp
            const int cond = (ins >> 5) & 7;
            std::uint32_t &reg = cond == 2 ? x : y;
            REQUIRE((cond == 2 || cond == 4));
            if (reg != 0)
                next = ins & 0x1F;
            --reg;
            break;
        }
        case 1: // wait 0 pin 0
            REQUIRE(ins == 0x2020);
            stall = dout;
            break;
        case 2: // in pins, 1
            REQUIRE(ins == 0x4001);
            isr = (isr << 1) | (dout ? 1u : 0u);
            break;
        case 4: // push noblock
            REQUIRE(ins == 0x8000);
            r.pushed.push_back(isr);
            isr = 0;
            r.pulses = edges;
            edges = 0;
            bit = 0;
            dout = false; // the next conversion is done at once
            break;
        case 5: { // mov
            const int dst = (ins >> 5) & 7, src = ins & 7;
            REQUIRE(dst == 2);
            y = src == 7 ? osr : y; // mov y, osr; mov y, y (nop)
            break;
        }
        case 7: // set x
            REQUIRE((ins & 0xE0) == 0x20);
            x = ins & 0x1F;
            break;
        default:
            FAIL("an instruction the model does not know");
        }
        ++cycle;
        if (stall)
            continue;
        for (int d = 0; d < delay; ++d, ++cycle)
            clock(side);
        pc = next >= n ? 0 : next; // .wrap
    }
    return r;
}

} // namespace

TEST_CASE("Pico 2: the PIO program clocks a bridge ADC's reading out", "[esp32][pico2][hx711]")
{
    for (int extra = 0; extra < 3; ++extra) {
        const BridgeRun r = run_bridge_program(0xA5C30F, extra, 3);
        REQUIRE(r.pushed.size() == 3);
        for (std::uint32_t v : r.pushed)
            CHECK(v == 0xA5C30Fu);
        CHECK(r.pulses == 25 + extra);
        // 2 MHz: SCK high 1 µs (60 µs would power the chip down), low at least 1 µs
        CHECK(r.high_max == 2);
        CHECK(r.low_min >= 2);
    }
    CHECK(run_bridge_program(0x800000, 0, 1).pushed.at(0) == 0x800000u); // the sign: the loop's
    CHECK(hylink::BRIDGE_PIO_HZ == 2000000u);
}

namespace {

/// A model of one PIO state machine running hylink's I2C program (i2c_pio_code: OUT with autopull
/// at 16 from halfword words, IN with autopush at 8, side-set on SCL's pindir, OUT/SET on SDA's,
/// OUT EXEC, WAIT on SCL, JMP PIN on SDA, IRQ WAIT) on an open-drain bus with one target: a
/// device with registers at `addr` (the first byte written sets the register, then each byte
/// goes to the next one; a read starts at the register), which stretches the clock after
/// acknowledging its address.
struct I2cBusModel
{
    // the state machine
    int pc = hylink::I2C_PIO_ENTRY, delay = 0;
    std::uint32_t x = 0, y = 0, osr = 0, isr = 0;
    int osr_count = 32, isr_count = 0; // bits shifted out (32: empty), in
    std::deque<std::uint16_t> tx;
    std::vector<std::uint8_t> rx;
    std::optional<std::uint16_t> exec;
    bool irq = false, stalled_on_tx = false;
    bool sda_dir = true, scl_dir = true; // released (the output enables are inverted)
    // the target
    std::uint8_t addr = 0x23;
    std::array<std::uint8_t, 256> regs{};
    std::uint8_t reg = 0;
    enum class T { Idle, Rx, Ack, Tx, TxAck } t = T::Idle;
    int bits = 0;
    std::uint8_t byte = 0;
    bool is_addr = false, reading = false, have_reg = false, master_ack = false;
    bool dev_sda = true;
    int stretch = 0;
    int starts = 0, stops = 0;
    // what the bus did
    bool sda = true, scl = true;
    long cycles = 0, last_rise = -1, last_fall = -1;
    std::vector<long> rise_gaps;
    long high_min = 1 << 30, low_min = 1 << 30; // SCL, in cycles

    bool sda_line() const { return sda_dir && dev_sda; }
    bool scl_line() const { return scl_dir && stretch == 0; }

    void target_rising()
    {
        if (t == T::Rx) {
            byte = static_cast<std::uint8_t>((byte << 1) | (sda_line() ? 1 : 0));
            ++bits;
        } else if (t == T::TxAck)
            master_ack = !sda_line();
    }
    void target_falling()
    {
        switch (t) {
        case T::Rx:
            if (bits < 8)
                return;
            if (is_addr) {
                if ((byte >> 1) != addr) {
                    t = T::Idle;
                    return;
                }
                reading = byte & 1;
                stretch = 40; // holds SCL low a while before the ACK's clock
            } else if (!have_reg) {
                reg = byte;
                have_reg = true;
            } else
                regs[reg++] = byte;
            dev_sda = false; // ACK
            t = T::Ack;
            return;
        case T::Ack:
            dev_sda = true;
            if (is_addr && reading) {
                is_addr = false;
                t = T::Tx;
                byte = regs[reg++];
                bits = 0;
                dev_sda = byte & 0x80;
            } else {
                is_addr = false;
                t = T::Rx;
                bits = 0;
                byte = 0;
            }
            return;
        case T::Tx:
            if (++bits == 8) {
                dev_sda = true;
                t = T::TxAck;
            } else
                dev_sda = (byte >> (7 - bits)) & 1;
            return;
        case T::TxAck:
            if (master_ack) {
                t = T::Tx;
                byte = regs[reg++];
                bits = 0;
                dev_sda = byte & 0x80;
            } else
                t = T::Idle;
            return;
        case T::Idle:
            return;
        }
    }

    /// One cycle of the state machine, then the bus and the target. False: stalled on an empty
    /// TX FIFO at its entry, or halted on the IRQ.
    void step()
    {
        ++cycles;
        if (stretch > 0)
            --stretch;
        stalled_on_tx = false;
        if (delay > 0)
            --delay;
        else if (!irq)
            execute();
        // the bus: START, STOP and the clock's edges, for the target
        const bool nsda = sda_line(), nscl = scl_line();
        if (nscl && scl && nsda != sda) {
            if (!nsda) { // START (or a repeated one)
                ++starts;
                t = T::Rx;
                bits = 0;
                byte = 0;
                is_addr = true;
                dev_sda = true;
            } else { // STOP
                ++stops;
                t = T::Idle;
                have_reg = false;
                dev_sda = true;
            }
        } else if (nscl && !scl) {
            if (last_rise >= 0)
                rise_gaps.push_back(cycles - last_rise);
            if (last_fall >= 0)
                low_min = std::min(low_min, cycles - last_fall);
            last_rise = cycles;
            target_rising();
        } else if (!nscl && scl) {
            high_min = std::min(high_min, cycles - last_rise);
            last_fall = cycles;
            target_falling();
        }
        sda = sda_line();
        scl = scl_line();
    }

    void execute()
    {
        const bool from_exec = exec.has_value();
        const std::uint16_t ins = from_exec ? *exec : hylink::i2c_pio_code[pc];
        exec.reset();
        if (ins & 0x1000) // side-set enabled: SCL's pindir
            scl_dir = ins & 0x0800;
        const int d = (ins >> 8) & 7;
        int next = pc == 17 ? hylink::I2C_PIO_ENTRY : pc + 1; // .wrap
        bool stall = false;
        const auto out_bits = [&](int n, std::uint32_t &v) {
            if (osr_count >= 16) { // autopull
                if (tx.empty())
                    return false;
                const std::uint16_t w = tx.front();
                tx.pop_front();
                osr = static_cast<std::uint32_t>(w) << 16; // PioWire::put: the top half
                osr_count = 0;
            }
            v = n == 32 ? osr : osr >> (32 - n);
            osr = n == 32 ? 0 : osr << n;
            osr_count = std::min(32, osr_count + n);
            return true;
        };
        switch (ins >> 13) {
        case 0: { // jmp
            const int cond = (ins >> 5) & 7;
            bool go = false;
            if (cond == 1)
                go = x == 0;
            else if (cond == 2)
                go = x-- != 0;
            else if (cond == 4)
                go = y-- != 0;
            else if (cond == 6)
                go = sda_line();
            else
                FAIL("a jmp condition the model does not know");
            if (go)
                next = ins & 0x1F;
            break;
        }
        case 1: // wait 1 pin, 1: SCL high
            REQUIRE((ins & 0xFF) == 0xA1);
            stall = !scl_line();
            break;
        case 2: // in pins, 1
            REQUIRE((ins & 0xFF) == 0x01);
            isr = (isr << 1) | (sda_line() ? 1u : 0u);
            if (++isr_count >= 8) { // autopush
                rx.push_back(static_cast<std::uint8_t>(isr));
                isr = 0;
                isr_count = 0;
            }
            break;
        case 3: { // out
            const int dst = (ins >> 5) & 7, n = (ins & 0x1F) ? (ins & 0x1F) : 32;
            std::uint32_t v = 0;
            if (!out_bits(n, v)) {
                stall = true;
                stalled_on_tx = pc == hylink::I2C_PIO_ENTRY;
                break;
            }
            if (dst == 1)
                x = v;
            else if (dst == 2)
                y = v;
            else if (dst == 4)
                sda_dir = v & 1;
            else if (dst == 7)
                exec = static_cast<std::uint16_t>(v);
            else
                REQUIRE(dst == 3); // null
            break;
        }
        case 5: // nop (mov y, y)
            REQUIRE((ins & 0xFF) == 0x42);
            break;
        case 6: // irq wait 0 rel: halts until the CPU clears it
            REQUIRE((ins & 0xFF) == 0x30);
            irq = true;
            break;
        case 7: { // set
            const int dst = (ins >> 5) & 7, v = ins & 0x1F;
            if (dst == 1)
                x = static_cast<std::uint32_t>(v);
            else if (dst == 4)
                sda_dir = v & 1;
            else
                FAIL("a set destination the model does not know");
            break;
        }
        default:
            FAIL("an instruction the model does not know");
        }
        if (stall)
            return; // the same instruction again; its side-set is already out
        if (!from_exec || (ins >> 13) == 0)
            pc = next;
        delay = d;
    }

    /// Runs the words to the end: true when the state machine is back waiting for words, false
    /// when it halted on a NAK. The bytes the bus carried are in rx.
    bool run(const std::uint16_t *w, std::size_t n)
    {
        std::size_t i = 0;
        for (long k = 0; k < 200000; ++k) {
            while (i < n && tx.size() < 4)
                tx.push_back(w[i++]);
            step();
            if (irq)
                return false;
            if (i == n && tx.empty() && stalled_on_tx)
                return true;
        }
        FAIL("the transfer did not end");
        return false;
    }
};

} // namespace

TEST_CASE("Pico 2: the PIO I2C program on a model of the bus", "[esp32][pico2][i2c]")
{
    I2cBusModel m;
    std::uint16_t w[hylink::I2C_MAX_WORDS];

    // a register write: 0x10 <- AB, CD, with a stop
    const std::uint8_t data[] = {0x10, 0xAB, 0xCD};
    std::size_t n = hylink::i2c_pio_words(w, false, 0x23, false, data, 3, true);
    REQUIRE(m.run(w, n));
    CHECK(m.regs[0x10] == 0xAB);
    CHECK(m.regs[0x11] == 0xCD);
    CHECK(m.starts == 1);
    CHECK(m.stops == 1);
    CHECK((m.sda && m.scl)); // idle
    // 32 cycles a bit (3.2 MHz at 100 kHz). SCL low 15 cycles at least (4.7 µs: the standard
    // mode's 4.7); high 13 (4.0 µs), but 8 after the target stretched the clock (the program's
    // `wait 1 pin, 1 [7]`): 2.5 µs at 100 kHz, 0.63 at 400 kHz (fast mode: 0.6)
    CHECK(std::ranges::count(m.rise_gaps, 32) >= 30);
    CHECK(m.high_min == 8);
    CHECK(m.low_min >= 15);
    std::vector<std::uint8_t> on_bus = {0x46, 0x10, 0xAB, 0xCD};
    CHECK(m.rx == on_bus); // every byte comes back through autopush: the CPU drops them

    // a register read as i2c_read_reg does it: the register without a stop, then a repeated
    // start and two bytes (the last one not acknowledged), a stop
    m.rx.clear();
    const std::uint8_t r = 0x10;
    n = hylink::i2c_pio_words(w, false, 0x23, false, &r, 1, false);
    REQUIRE(m.run(w, n));
    CHECK(m.stops == 1); // held
    n = hylink::i2c_pio_words(w, true, 0x23, true, nullptr, 2, true);
    REQUIRE(m.run(w, n));
    CHECK(m.starts == 3);
    CHECK(m.stops == 2);
    on_bus = {0x46, 0x10, 0x47, 0xAB, 0xCD}; // the address byte, then what was read
    CHECK(m.rx == on_bus);
    CHECK((m.sda && m.scl));

    // nobody at 0x24: the address is not acknowledged, the state machine halts on its IRQ
    I2cBusModel none;
    n = hylink::i2c_pio_words(w, false, 0x24, false, data, 1, true);
    CHECK(!none.run(w, n));
}

TEST_CASE("Pico 2: I2C buses on the PIO", "[esp32][pico2][i2c]")
{
    auto c = parse_config(R"({"board":"rpipico2","buses":[
        {"kind":"i2c","sda":4,"scl":5,"devices":[{"type":"bh1750"}]},
        {"kind":"i2c","name":"i2c1","sda":2,"scl":3},
        {"kind":"i2c","name":"pio","sda":10,"scl":11,"pio":true,"freq":100000,
         "devices":[{"type":"sht31"}]},
        {"kind":"i2c","name":"pio2","sda":12,"scl":13,"pio":true,
         "devices":[{"type":"bmp180"}]}]})");
    REQUIRE(c);
    CHECK(problems(*c).empty());
    CHECK(i2c_controllers(*c) == std::vector{1, 2, pio_i2c, pio_i2c});
    CHECK(pio_machines_left(*c) == 10);
    CHECK(board("rpipico2")->i2c_name(pio_i2c) == "PIO");
    // the JSON has "pio" only where it is (an older config, its hash, stay)
    CHECK(to_json(*c).contains(R"("pio":true)"));
    CHECK(!to_json(default_config("rpipico2")).contains(R"("pio":)"));
    CHECK(parse_config(to_json(*c)) == c);

    const Project p = generate(*c);
    const std::string &m = p.main_cpp;
    CHECK(m.contains("static hylink::PioWire hy_pio0(10, 11); // pio"));
    CHECK(m.contains("static hylink::PioWire hy_pio1(12, 13); // pio2"));
    CHECK(m.contains("hy_pio0.setClock(100000);"));
    CHECK(m.contains("hy_pio1.begin();"));
    CHECK(m.contains("hylink::wires[2] = &hy_pio0;"));
    CHECK(m.contains("hylink::wires[3] = &hy_pio1;"));
    CHECK(m.contains("hylink::SHT31, 0x44,"));
    CHECK(m.contains(", 2, hylink::SHT31,")); // on wires[2]
    CHECK(m.contains(", 3, hylink::BMP180,"));
    CHECK(m.contains(", 0, hylink::BH1750,"));
    // the buses begin before the bridge ADCs take their state machines
    CHECK(m.find("hy_pio0.begin();") < m.find("void hy_failsafe"));

    // the pins the PIO gets: the first free two in a row
    Config d = default_config("rpipico2");
    CHECK(i2c_pins_for(d, pio_i2c) == std::pair{0, 1});
    PinConfig in;
    in.gpio = 1;
    in.mode = Mode::In;
    d.pins.push_back(in);
    CHECK(i2c_pins_for(d, pio_i2c) == std::pair{2, 3});
    CHECK(!i2c_pins_for(default_config("blackpill_f411ce"), pio_i2c)); // no PIO there

    // SCL not after SDA; a board without PIO; three hardware buses; out of state machines
    auto bad = parse_config(R"({"board":"rpipico2","buses":[
        {"kind":"i2c","name":"a","sda":10,"scl":12,"pio":true},
        {"kind":"i2c","name":"b","sda":4,"scl":5},
        {"kind":"i2c","name":"c","sda":2,"scl":3},
        {"kind":"i2c","name":"d","sda":8,"scl":9}]})");
    REQUIRE(bad);
    auto pr = problems(*bad);
    const auto has = [&pr](std::string_view s) {
        return std::ranges::any_of(pr, [s](const std::string &x) { return x.contains(s); });
    };
    CHECK(has("a: on the PIO, SCL is the pin after SDA (GP11)"));
    CHECK(has("at most 2 I2C buses on them (more on the PIO)"));
    auto esp = parse_config(R"({"buses":[{"kind":"i2c","sda":21,"scl":22,"pio":true}]})");
    REQUIRE(esp);
    pr = problems(*esp);
    CHECK(has("the ESP32-WROOM-32 has no PIO"));
    std::string many = R"({"board":"rpipico2","buses":[)";
    for (int k = 0; k < 8; ++k)
        many += std::format(R"({{"kind":"hx711","name":"h{}","dout":{},"sck":{}}},)", k, k * 2,
                            k * 2 + 1);
    for (int k = 0; k < 5; ++k)
        many += std::format(R"({{"kind":"i2c","name":"p{}","sda":{},"scl":{},"pio":true}}{})", k,
                            16 + (k % 3) * 2, 17 + (k % 3) * 2, k < 4 ? "," : "");
    many += "]}";
    auto lots = parse_config(many);
    REQUIRE(lots);
    CHECK(pio_machines_left(*lots) == -1);
    pr = problems(*lots);
    CHECK(has("PIO I2C buses and bridge ADCs: the Raspberry Pi Pico 2 has 12 PIO state machines"));
}
