// The firmware model of the `esp32` node: config, channels, the wire codec against the board's own
// (hylink.h compiled on the host), the generated project.
#include <algorithm>
#include <fstream>
#include <sstream>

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
