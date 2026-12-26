// The esp32 node through a socat pty pair, the test playing the board (skipped when socat is
// missing). Never opens a real port of the machine.
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QProcess>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/esp32/config.hpp"
#include "hy/esp32/wire.hpp"
#include "hy/io_esp32/nodes.hpp"
#include "hy/io_runtime/qt_io_runtime.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

QCoreApplication &app()
{
    static int argc = 1;
    static char name[] = "esp32_test";
    static char *argv[] = {name, nullptr};
    static QCoreApplication a(argc, argv);
    return a;
}

/// A socat pty pair; `a` for the node, `b` for the test.
struct PtyPair
{
    std::filesystem::path dir, a, b;
    QProcess socat;

    explicit PtyPair(const std::filesystem::path &socat_path)
    {
        dir = std::filesystem::temp_directory_path() / ("hy-esp32-" + std::to_string(::getpid()));
        std::filesystem::create_directories(dir);
        a = dir / "a";
        b = dir / "b";
        socat.start(QString::fromStdString(socat_path.string()),
                    {QString::fromStdString("pty,raw,echo=0,link=" + a.string()),
                     QString::fromStdString("pty,raw,echo=0,link=" + b.string())});
        for (int i = 0; i < 200 && !(std::filesystem::exists(a) && std::filesystem::exists(b)); ++i)
            ::usleep(10'000);
    }
    ~PtyPair()
    {
        socat.kill();
        socat.waitForFinished(2000);
        std::filesystem::remove_all(dir);
    }
};

/// The test's end of the pair, raw, non-blocking reads with a timeout.
struct Peer
{
    int fd = -1;
    explicit Peer(const std::filesystem::path &p)
    {
        fd = ::open(p.c_str(), O_RDWR | O_NOCTTY);
        if (fd >= 0) {
            termios t{};
            ::tcgetattr(fd, &t);
            ::cfmakeraw(&t);
            ::tcsetattr(fd, TCSANOW, &t);
        }
    }
    ~Peer()
    {
        if (fd >= 0)
            ::close(fd);
    }
    void write(std::string_view s) const
    {
        REQUIRE(::write(fd, s.data(), s.size()) == ssize_t(s.size()));
    }
    void write(const std::vector<std::uint8_t> &b) const
    {
        REQUIRE(::write(fd, b.data(), b.size()) == ssize_t(b.size()));
    }
    /// Frames from the engine until `pred` holds for one (or the time is up).
    std::optional<esp32::wire::Message> frame(auto pred, std::chrono::milliseconds timeout = 3000ms)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            pollfd p{fd, POLLIN, 0};
            if (::poll(&p, 1, 50) <= 0)
                continue;
            std::uint8_t buf[256];
            const auto k = ::read(fd, buf, sizeof buf);
            if (k <= 0)
                continue;
            for (const auto &f : deframer.push(std::span(buf, static_cast<std::size_t>(k))))
                if (auto m = esp32::wire::decode(f); m && pred(*m))
                    return m;
        }
        return std::nullopt;
    }
    esp32::wire::Deframer deframer;
    std::string read_until(std::size_t n, std::chrono::milliseconds timeout = 3000ms) const
    {
        std::string got;
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (got.size() < n && std::chrono::steady_clock::now() < deadline) {
            pollfd p{fd, POLLIN, 0};
            if (::poll(&p, 1, 50) > 0) {
                char buf[256];
                const auto k = ::read(fd, buf, sizeof buf);
                if (k > 0)
                    got.append(buf, static_cast<std::size_t>(k));
            }
        }
        return got;
    }
};

Registry registry()
{
    Registry r = nodes_std::make_registry();
    io_esp32::register_nodes(r);
    return r;
}

constexpr const char *config_json = R"({"baud":115200,"pins":[
    {"gpio":2,"mode":"out","name":"led"},
    {"gpio":4,"mode":"in","name":"button"},
    {"gpio":34,"mode":"adc","name":"pot"},
    {"gpio":5,"mode":"pwm","name":"fan","bits":8}],
  "buses":[{"kind":"i2c","devices":[{"type":"bh1750","name":"light"}]}]})";

bool status_is(const Engine &e, NodeId n, std::string_view s)
{
    const std::string *st = e.node_status(n);
    return st && *st == s;
}

std::vector<std::uint8_t> board(esp32::wire::Message m)
{
    return esp32::wire::encode(m);
}

} // namespace

TEST_CASE("esp32: ports come from the firmware config", "[esp32]")
{
    testing::Harness h(registry());
    NodeDef def("esp32");
    def.attrs["code"] = Value::string(config_json);
    const NodeId n = h.engine.add_node(def);
    // (no IO runtime here: the node says so; its ports are made all the same)
    const Ports *p = h.engine.ports(n);
    REQUIRE(p);
    REQUIRE(p->inlets.size() == 2);
    REQUIRE(p->inlets[0].name == "led");
    REQUIRE(p->inlets[1].name == "fan");
    REQUIRE(p->outlets.size() == 5);
    REQUIRE(p->outlets[0].name == "button");
    REQUIRE(p->outlets[2].name == "light.lux");
    REQUIRE(p->outlets[3].name == "link"); // then the node's own two
    REQUIRE(p->outlets[4].name == "reset");

    NodeDef plain("esp32"); // no config: the on-board LED
    const NodeId d = h.engine.add_node(plain);
    REQUIRE(h.engine.ports(d)->inlets.size() == 1);

    NodeDef bad("esp32");
    bad.attrs["code"] = Value::string("{\"pins\":[{\"gpio\":2,\"mode\":\"laser\"}]}");
    REQUIRE(h.error(h.engine.add_node(bad)));
}

TEST_CASE("blackpill: the same node on a Black Pill", "[esp32][blackpill]")
{
    testing::Harness h(registry());
    NodeDef plain("blackpill"); // no config: the LED on PC13
    const NodeId d = h.engine.add_node(plain);
    REQUIRE(h.engine.ports(d)->inlets.size() == 1);
    REQUIRE(h.engine.ports(d)->inlets[0].name == "led");

    NodeDef adc("blackpill");
    adc.attrs["code"] =
        Value::string(R"({"board":"blackpill_f411ce","pins":[{"gpio":0,"mode":"adc"}]})");
    const NodeId a = h.engine.add_node(adc);
    REQUIRE(h.engine.ports(a)->outlets[0].name == "adc_pa0");

    // an ESP32's firmware on a blackpill node: the ports are made all the same (the node says
    // so when it starts)
    NodeDef other("blackpill");
    other.attrs["code"] = Value::string(config_json);
    const NodeId o = h.engine.add_node(other);
    REQUIRE(h.engine.ports(o));
    CHECK(h.engine.ports(o)->inlets[0].name == "led");
}

TEST_CASE("esp32s3: the same node on an ESP32-S3", "[esp32][s3]")
{
    testing::Harness h(registry());
    NodeDef plain("esp32s3"); // no config: no pin (the LED is an RGB one)
    const NodeId d = h.engine.add_node(plain);
    REQUIRE(h.engine.ports(d)->inlets.empty());
    REQUIRE(h.engine.ports(d)->outlets.size() == 2); // link, reset

    NodeDef touch("esp32s3");
    touch.attrs["code"] = Value::string(
        R"({"board":"esp32-s3-devkitc-1","pins":[{"gpio":4,"mode":"touch","name":"pad"}]})");
    const NodeId t = h.engine.add_node(touch);
    REQUIRE(h.engine.ports(t)->outlets[0].name == "pad");
}

TEST_CASE("pico2: the same node on a Pico 2", "[esp32][pico2]")
{
    testing::Harness h(registry());
    NodeDef plain("pico2"); // no config: the LED on GP25
    const NodeId d = h.engine.add_node(plain);
    REQUIRE(h.engine.ports(d)->inlets.size() == 1);
    CHECK(h.engine.ports(d)->inlets[0].name == "led");

    NodeDef adc("pico2");
    adc.attrs["code"] = Value::string(
        R"({"board":"rpipico2","pins":[{"gpio":26,"mode":"adc"}],
            "buses":[{"kind":"hx711","name":"scale","dout":14,"sck":15},
                     {"kind":"uart","tx":0,"rx":1,"devices":[{"type":"mhz19b","name":"air"}]}]})");
    const NodeId a = h.engine.add_node(adc);
    REQUIRE(h.engine.ports(a)->outlets[0].name == "adc26");
    CHECK(h.engine.ports(a)->outlets[1].name == "scale.value");
    CHECK(h.engine.ports(a)->inlets[0].name == "scale.tare");
    CHECK(h.engine.ports(a)->outlets[2].name == "air.co2");
    CHECK(h.engine.ports(a)->outlets[3].name == "air.temperature");
    CHECK(h.engine.ports(a)->outlets[4].name == "air.ready");
    CHECK(h.engine.ports(a)->outlets[4].ty == PortType::Int);
    CHECK(h.engine.ports(a)->inlets[1].name == "air.calibrate");
}

TEST_CASE("esp32: hello, values both ways through a pty pair", "[esp32]")
{
    HY_REQUIRE_PROGRAM(socat, "socat");
    app();
    PtyPair pair(socat);
    REQUIRE(std::filesystem::exists(pair.a));
    Peer peer(pair.b);
    REQUIRE(peer.fd >= 0);

    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    NodeDef def("esp32");
    def.args = {Value::string(pair.a.string())};
    def.attrs["code"] = Value::string(config_json);
    const NodeId n = e.add_node(def);
    const auto button = testing::probe(e, n, 0);
    const auto pot = testing::probe(e, n, 1);
    const auto lux = testing::probe(e, n, 2);
    const esp32::Config cfg = *esp32::parse_config(config_json);

    // the engine says hello until the board answers
    using esp32::wire::Type;
    bool hello = false;
    testing::wait_for(e, 3000ms, [&] {
        hello = hello || peer.frame([](auto &m) { return m.type == Type::Hello; }, 50ms);
        return hello;
    });
    REQUIRE(hello);

    // a value sent before the board is ready waits for it
    e.send(PortRef{n, 0}, Value::from(1));

    esp32::wire::Message info;
    info.type = Type::Info;
    info.info = {esp32::wire::version, esp32::config_hash(cfg), 5};
    peer.write(board(info));
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "ready"); });
    REQUIRE(status_is(e, n, "ready"));
    REQUIRE(!e.node_error(n));

    std::optional<esp32::wire::Message> set;
    testing::wait_for(e, 3000ms, [&] {
        set = peer.frame([](auto &m) { return m.type == Type::Set; }, 50ms);
        return set.has_value();
    });
    REQUIRE(set);
    REQUIRE(set->values == std::vector<esp32::wire::Sample>{{0, 1}});

    e.send(PortRef{n, 1}, Value::from(0.5)); // fan: 8-bit duty
    set.reset();
    testing::wait_for(e, 3000ms, [&] {
        set = peer.frame([](auto &m) { return m.type == Type::Set; }, 50ms);
        return set.has_value();
    });
    REQUIRE(set);
    REQUIRE(set->values == std::vector<esp32::wire::Sample>{{3, 128}});

    esp32::wire::Message v;
    v.type = Type::Values;
    v.values = {{1, 1}, {2, 4095}};
    esp32::wire::Message f;
    f.type = Type::Floats;
    f.floats = {{4, 123.5f}};
    auto bytes = board(v);
    const auto fb = board(f);
    bytes.insert(bytes.end(), fb.begin(), fb.end());
    peer.write(bytes);
    testing::wait_for(e, 3000ms, [&] { return lux.len() >= 1 && pot.len() >= 1; });
    REQUIRE(button.values() == std::vector{Value::from(1)});
    REQUIRE(pot.values() == std::vector{Value::from(1.0)});
    REQUIRE(lux.values() == std::vector{Value::from(123.5)});
}

TEST_CASE("esp32: the MH-Z19B's ready is an int, there before the reading", "[esp32][mhz19]")
{
    HY_REQUIRE_PROGRAM(socat, "socat");
    app();
    PtyPair pair(socat);
    Peer peer(pair.b);
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    constexpr const char *json = R"({"baud":115200,"buses":[{"kind":"uart","tx":25,"rx":26,
        "devices":[{"type":"mhz19b","name":"air"}]}]})";
    NodeDef def("esp32");
    def.args = {Value::string(pair.a.string())};
    def.attrs["code"] = Value::string(json);
    const NodeId n = e.add_node(def);
    const auto co2 = testing::probe(e, n, 0);
    const auto ready = testing::probe(e, n, 2);
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "open"); });
    esp32::wire::Message info;
    info.type = esp32::wire::Type::Info;
    info.info = {esp32::wire::version, esp32::config_hash(*esp32::parse_config(json)), 4};
    peer.write(board(info));
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "ready"); });
    REQUIRE(status_is(e, n, "ready"));
    esp32::wire::Message f;
    f.type = esp32::wire::Type::Floats;
    f.floats = {{2, 1.0f}, {0, 544.0f}, {1, 25.0f}};
    peer.write(board(f));
    testing::wait_for(e, 3000ms, [&] { return co2.len() >= 1; });
    REQUIRE(ready.values() == std::vector{Value::from(1)});
    REQUIRE(co2.values() == std::vector{Value::from(544.0)});
}

TEST_CASE("esp32: another firmware on the board", "[esp32]")
{
    HY_REQUIRE_PROGRAM(socat, "socat");
    app();
    PtyPair pair(socat);
    Peer peer(pair.b);
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    NodeDef def("esp32");
    def.args = {Value::string(pair.a.string())};
    def.attrs["code"] = Value::string(config_json);
    const NodeId n = e.add_node(def);
    const auto button = testing::probe(e, n, 0);
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "open"); });

    esp32::wire::Message info;
    info.type = esp32::wire::Type::Info;
    info.info = {esp32::wire::version, 0x12345678, 5};
    peer.write(board(info));
    testing::wait_for(e, 3000ms, [&] { return e.node_error(n) != nullptr; });
    REQUIRE(e.node_error(n));
    REQUIRE(e.node_error(n)->contains("another firmware"));

    esp32::wire::Message v;
    v.type = esp32::wire::Type::Values;
    v.values = {{1, 1}};
    peer.write(board(v));
    testing::run_until(e, 200ms, [] { return false; });
    REQUIRE(button.len() == 0); // nothing goes through
}

TEST_CASE("esp32: pings, a silent board, a reboot (X-45)", "[esp32]")
{
    HY_REQUIRE_PROGRAM(socat, "socat");
    app();
    PtyPair pair(socat);
    Peer peer(pair.b);
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    constexpr const char *cfg_json =
        R"({"baud":115200,"pins":[{"gpio":2,"mode":"out","name":"led"}],
      "buses":[{"kind":"stepper","name":"x","step":25,"dir":26}]})";
    NodeDef def("esp32");
    def.args = {Value::string(pair.a.string())};
    def.attrs["code"] = Value::string(cfg_json);
    const NodeId n = e.add_node(def);
    // inlets: led, x.target, x.speed, x.zero; outlets: x.position, link, reset
    const auto link = testing::probe(e, n, 1);
    const auto reset = testing::probe(e, n, 2);
    const esp32::Config cfg = *esp32::parse_config(cfg_json);
    using esp32::wire::Type;
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "open"); });

    e.send(PortRef{n, 0}, Value::from(1));    // led
    e.send(PortRef{n, 1}, Value::from(-500)); // x.target
    esp32::wire::Message info;
    info.type = Type::Info;
    info.info = {esp32::wire::version, esp32::config_hash(cfg), 5, 0xABCD, 1};
    const auto ready_and_sets = [&](std::size_t want) {
        peer.write(board(info));
        std::vector<esp32::wire::Sample> got;
        testing::wait_for(e, 3000ms, [&] {
            if (auto m = peer.frame([](auto &x) { return x.type == Type::Set; }, 50ms))
                got.insert(got.end(), m->values.begin(), m->values.end());
            return got.size() >= want;
        });
        testing::run_until(e, 200ms, [] { return false; }); // a late one would show
        while (auto m = peer.frame([](auto &x) { return x.type == Type::Set; }, 20ms))
            got.insert(got.end(), m->values.begin(), m->values.end());
        return got;
    };
    auto sets = ready_and_sets(2);
    REQUIRE(status_is(e, n, "ready"));
    REQUIRE(sets ==
            std::vector<esp32::wire::Sample>{{0, 1}, {1, static_cast<std::uint32_t>(-500)}});
    // 0 while the port opened, 1 once the board answered
    testing::wait_for(e, 1000ms, [&] { return link.len() >= 2; });
    REQUIRE(link.values() == (std::vector{Value::from(0), Value::from(1)}));

    // the engine pings; the board answers
    bool pinged = false;
    for (int i = 0; i < 3; ++i) {
        testing::wait_for(e, 1000ms, [&] {
            pinged = peer.frame([](auto &x) { return x.type == Type::Ping; }, 50ms).has_value();
            return pinged;
        });
        REQUIRE(pinged);
        esp32::wire::Message pong;
        pong.type = Type::Pong;
        peer.write(board(pong));
    }
    REQUIRE(!e.node_error(n));

    // silence: an error, link 0, HELLO again
    testing::wait_for(e, 4000ms, [&] { return e.node_error(n) != nullptr; });
    REQUIRE(e.node_error(n));
    REQUIRE(e.node_error(n)->contains("silent"));
    REQUIRE(link.values() == (std::vector{Value::from(0), Value::from(1), Value::from(0)}));
    bool hello = false;
    testing::wait_for(e, 2000ms, [&] {
        hello = peer.frame([](auto &x) { return x.type == Type::Hello; }, 50ms).has_value();
        return hello;
    });
    REQUIRE(hello);

    // the same boot answers again: everything is sent again, the target too; no reset
    sets = ready_and_sets(2);
    REQUIRE(!e.node_error(n));
    REQUIRE(sets.size() == 2);
    REQUIRE(link.values().back() == Value::from(1));
    REQUIRE(reset.len() == 0);

    // a new boot (a brownout): reset says why; the old target is not sent again
    info.info.boot = 0x1234;
    info.info.reset = static_cast<std::uint8_t>(esp32::wire::ResetReason::Brownout);
    sets = ready_and_sets(1);
    REQUIRE(sets == std::vector<esp32::wire::Sample>{{0, 1}});
    testing::wait_for(e, 1000ms, [&] { return reset.len() >= 1; });
    REQUIRE(reset.values() == std::vector{Value::symbol("brownout")});
}

TEST_CASE("esp32: bytes but no frame: the port is opened again", "[esp32]")
{
    HY_REQUIRE_PROGRAM(socat, "socat");
    app();
    PtyPair pair(socat);
    Peer peer(pair.b);
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    NodeDef def("esp32");
    def.args = {Value::string(pair.a.string())};
    def.attrs["code"] = Value::string(config_json);
    const NodeId n = e.add_node(def);
    const esp32::Config cfg = *esp32::parse_config(config_json);
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "open"); });

    // what a board at 921600 looks like read at 115200: bytes, never a frame
    testing::wait_for(e, 6000ms, [&] {
        peer.write(std::string_view("D`\x14o\xf1"
                                    "D`\x11o\xfc"));
        testing::run_until(e, 100ms, [] { return false; });
        return e.node_error(n) && e.node_error(n)->contains("no frame");
    });
    REQUIRE(e.node_error(n));
    REQUIRE(e.node_error(n)->contains("no frame at 115200 baud"));

    // opened again: HELLO, and the board answers this time
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "open"); });
    REQUIRE(status_is(e, n, "open"));
    bool hello = false;
    testing::wait_for(e, 3000ms, [&] {
        hello = peer.frame([](auto &m) { return m.type == esp32::wire::Type::Hello; }, 50ms)
                    .has_value();
        return hello;
    });
    REQUIRE(hello);
    esp32::wire::Message info;
    info.type = esp32::wire::Type::Info;
    info.info = {esp32::wire::version, esp32::config_hash(cfg), 5};
    peer.write(board(info));
    testing::wait_for(e, 3000ms, [&] { return status_is(e, n, "ready"); });
    REQUIRE(status_is(e, n, "ready"));
    REQUIRE(!e.node_error(n));
}
