// Loads the example plugin into an engine and runs its nodes. Port of
// rust:crates/hy-plugin-api/tests/plugin.rs, plus what ABI v2 adds (ADR-0014): timers, on_attr,
// state, arrays and frames, reload.
#include <filesystem>
#include <fstream>

#include <unistd.h>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/plugin/host.hpp"
#include "hy/sys/dynlib.hpp"

using namespace hy;
using hy::testing::Harness;
using namespace std::chrono_literals;

namespace {

const std::filesystem::path example = HY_EXAMPLE_PLUGIN;
const std::filesystem::path example_v2 = HY_EXAMPLE_PLUGIN_V2;

const std::vector<std::string> example_types = {"example.scale", "example.ticker", "example.panics",
                                                "example.metro", "example.accum",  "example.stats",
                                                "example.invert"};

Registry registry_with_plugin()
{
    Registry reg = nodes_std::make_registry();
    auto info = plugin::load(reg, example);
    REQUIRE(info.has_value());
    REQUIRE(info->name == "example");
    REQUIRE(info->version == "0.1.0");
    REQUIRE(info->types == example_types);
    REQUIRE(info->skipped.empty());
    return reg;
}

Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}

bool contains(const std::optional<std::string> &s, std::string_view part)
{
    return s && s->find(part) != std::string::npos;
}

} // namespace

TEST_CASE("the plugin registers documented node types", "[plugin]")
{
    const Registry reg = registry_with_plugin();
    const auto f = reg.get("example.scale");
    REQUIRE(f);
    REQUIRE(f->doc().category == "example");
    REQUIRE(f->doc().args == "[factor=2]");
    REQUIRE(f->doc().description.find("Multiplies") != std::string::npos);
}

TEST_CASE("plugin nodes work like any other", "[plugin]")
{
    Harness h(registry_with_plugin());
    const NodeId n = h.add("example.scale 3");
    const Ports *ports = h.engine.ports(n);
    REQUIRE(ports->inlets.size() == 2);
    REQUIRE(ports->outlets.size() == 1);
    REQUIRE(ports->inlets[1].name == "factor");
    REQUIRE(ports->inlets[1].ty == PortType::Number);
    const auto out = h.probe(n, 0);
    h.send(n, 0, I(5));
    REQUIRE(out.take() == std::vector{F(15.0)});
    // the right inlet sets the factor
    h.send(n, 1, F(0.5));
    h.send(n, 0, I(5));
    REQUIRE(out.take() == std::vector{F(2.5)});
    // the default
    const NodeId d = h.add("example.scale");
    const auto dout = h.probe(d, 0);
    h.send(d, 0, I(4));
    REQUIRE(dout.take() == std::vector{F(8.0)});
    // they connect to other nodes
    const NodeId plus = h.add("+ 1");
    h.connect(n, 0, plus, 0);
    const auto res = h.probe(plus, 0);
    h.send(n, 0, I(2));
    REQUIRE(res.take() == std::vector{F(2.0)});
}

TEST_CASE("errors from the plugin become node errors", "[plugin]")
{
    Harness h(registry_with_plugin());
    const NodeId bad = h.add("example.scale loud");
    REQUIRE(contains(h.error(bad), "must be a number"));
    const NodeId t = h.add("example.ticker 0");
    REQUIRE(contains(h.error(t), "at least 1 ms"));
    const NodeId n = h.add("example.scale");
    h.send(n, 0, Value::symbol("text"));
    REQUIRE(contains(h.error(n), "expected a number"));
}

TEST_CASE("an exception in a plugin does not take the engine down", "[plugin]")
{
    Harness h(registry_with_plugin());
    const NodeId p = h.add("example.panics");
    h.send(p, 0, Value::bang());
    REQUIRE(contains(h.error(p), "panicked"));
    REQUIRE(contains(h.error(p), "this is what a bug looks like"));
    const NodeId n = h.add("example.scale 2");
    const auto out = h.probe(n, 0);
    h.send(n, 0, I(1));
    REQUIRE(out.take() == std::vector{F(2.0)});
    h.send(p, 0, Value::bang()); // and the same node may be hit again
}

TEST_CASE("a plugin thread sends values back into the patch", "[plugin]")
{
    Engine engine(registry_with_plugin(), ClockMode::Real);
    const NodeId t = *engine.add_node_text("example.ticker 5");
    const auto probe = testing::probe(engine, t, 0);
    engine.send(PortRef{t, 0}, Value::bang());
    testing::run_until(engine, 5000ms, [&] { return probe.len() >= 4; });
    const auto got = probe.take();
    REQUIRE(got.size() >= 4);
    REQUIRE(std::vector(got.begin(), got.begin() + 3) == std::vector{I(1), I(2), I(3)});
    REQUIRE(*engine.node_status(t) == "running");
    // 0 stops it: no more values
    engine.send(PortRef{t, 0}, I(0));
    testing::run_until(engine, 10ms, [] { return false; });
    REQUIRE(*engine.node_status(t) == "stopped");
    probe.take();
    testing::run_until(engine, 80ms, [] { return false; });
    REQUIRE(probe.take().size() <= 1); // a value already on its way may still arrive
}

TEST_CASE("removing a plugin node stops its threads", "[plugin]")
{
    Engine engine(registry_with_plugin(), ClockMode::Real);
    const NodeId t = *engine.add_node_text("example.ticker 2");
    engine.send(PortRef{t, 0}, Value::bang());
    testing::run_until(engine, 60ms, [] { return false; });
    // destroying the node joins the plugin's thread; hanging here would be the failure
    REQUIRE(engine.remove_node(t).has_value());
    testing::run_until(engine, 30ms, [] { return false; });
}

TEST_CASE("files that are not plugins are refused with a reason", "[plugin]")
{
    Registry reg = nodes_std::make_registry();
    REQUIRE(!plugin::load(reg, "/nonexistent/lib.so").has_value());
    const auto err = plugin::load(reg, "libc.so.6");
    REQUIRE(!err.has_value());
    REQUIRE(err.error().find("not a Hydridae plugin") != std::string::npos);
}

TEST_CASE("a plugin built for ABI version 1 is refused", "[plugin]")
{
    Registry reg = nodes_std::make_registry();
    const auto err = plugin::load(reg, HY_ABI_V1_PLUGIN);
    REQUIRE(!err.has_value());
    REQUIRE(err.error().find("the plugin uses plugin ABI version 1, this engine uses 2: rebuild it "
                             "against the same hy_plugin.h") != std::string::npos);
}

TEST_CASE("a node type whose name is taken is skipped, not replaced", "[plugin]")
{
    Registry reg = nodes_std::make_registry();
    REQUIRE(plugin::load(reg, example).has_value());
    const auto again = plugin::load(reg, example);
    REQUIRE(again.has_value());
    REQUIRE(again->types.empty());
    REQUIRE(again->skipped.size() == example_types.size());
}

// --------------------------------------------------------------------------- ABI v2 additions

TEST_CASE("plugin timers run on the engine's clock", "[plugin][v2]")
{
    Harness h(registry_with_plugin());
    const NodeId m = h.add("example.metro 10");
    const auto out = h.probe(m, 0);
    h.bang(m);
    h.advance_ms(35);
    REQUIRE(out.take() == std::vector{I(1), I(2), I(3)});
    h.send(m, 0, I(0)); // cancels
    h.advance_ms(50);
    REQUIRE(out.take().empty());
    // removing the node cancels its timers
    h.bang(m);
    REQUIRE(h.engine.remove_node(m).has_value());
    h.advance_ms(50);
    REQUIRE(out.take().empty());
}

TEST_CASE("on_attr applies in place; state survives a recreation", "[plugin][v2]")
{
    Harness h(registry_with_plugin());
    const NodeId a = h.add("example.accum @scale 2");
    const auto out = h.probe(a, 0);
    h.send(a, 0, I(1));
    h.send(a, 0, I(2));
    REQUIRE(out.take() == std::vector{F(2.0), F(6.0)});
    h.logs();
    // applied in place: no recreation, nothing restored
    REQUIRE(h.engine.set_attr(a, "scale", I(10)).has_value());
    REQUIRE(h.logs().empty());
    h.send(a, 0, I(1));
    REQUIRE(out.take() == std::vector{F(40.0)});
    // not applied: recreated, the sum comes along
    REQUIRE(h.engine.set_attr(a, "color", Value::symbol("red")).has_value());
    const auto logs = h.logs();
    REQUIRE(std::ranges::find(logs, "restored sum 4.0") != logs.end());
    h.send(a, 0, I(1));
    REQUIRE(out.take() == std::vector{F(50.0)}); // sum 5, @scale 10 from the patch
}

TEST_CASE("arrays and frames cross the boundary both ways", "[plugin][v2]")
{
    Harness h(registry_with_plugin());
    const NodeId s = h.add("example.stats");
    const auto stats = h.probe(s, 0);
    const auto doubled = h.probe(s, 1);
    h.send(s, 0, Value::array(Array::f32({1.0f, 2.0f, 6.0f})));
    REQUIRE(doubled.take() == std::vector{Value::array(Array::f64({2.0, 4.0, 12.0}))});
    REQUIRE(stats.take() == std::vector{Value::dict({{Symbol::intern("mean"), F(3.0)},
                                                     {Symbol::intern("min"), F(1.0)},
                                                     {Symbol::intern("max"), F(6.0)},
                                                     {Symbol::intern("n"), I(3)}})});

    const NodeId inv = h.add("example.invert");
    const auto frame = h.probe(inv, 0);
    Image img;
    img.width = 2;
    img.height = 2;
    img.stride = 2;
    img.format = PixelFormat::Gray8;
    img.frame = 7;
    img.data = std::make_shared<const std::vector<std::uint8_t>>(
        std::vector<std::uint8_t>{0, 10, 200, 255});
    h.send(inv, 0, Value::image(img));
    Image want = img;
    want.data = std::make_shared<const std::vector<std::uint8_t>>(
        std::vector<std::uint8_t>{255, 245, 55, 0});
    REQUIRE(frame.take() == std::vector{Value::image(want)});
}

TEST_CASE("a changed plugin file is reloaded: nodes recreated with their state", "[plugin][v2]")
{
    // A private copy that the test overwrites with the newer build.
    const auto dir =
        std::filesystem::temp_directory_path() / ("hy-plugin-test-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    const auto file = dir / "libexample.so";
    std::filesystem::copy_file(example, file, std::filesystem::copy_options::overwrite_existing);

    Harness h(nodes_std::make_registry());
    plugin::Host host;
    const auto info = host.load(h.engine, file);
    REQUIRE(info.has_value());
    const NodeId sc = h.add("example.scale 3");
    const NodeId acc = h.add("example.accum");
    const NodeId hello = h.add("example.hello"); // not there yet: a stub
    REQUIRE(h.error(hello));
    const auto sc_out = h.probe(sc, 0);
    const auto acc_out = h.probe(acc, 0);
    h.send(acc, 0, I(5));
    h.send(sc, 0, I(2));
    REQUIRE(sc_out.take() == std::vector{F(6.0)});
    REQUIRE(acc_out.take() == std::vector{F(5.0)});

    // unchanged: nothing happens
    REQUIRE(host.reload_changed(h.engine).empty());

    // the newer build lands in place (a different size; the time moves forward too)
    std::filesystem::copy_file(example_v2, file, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + 2s);
    const auto log = host.reload_changed(h.engine);
    REQUIRE(log.size() == 1);
    INFO(log[0]);
    REQUIRE(log[0].find("reloaded example 0.2.0 (8 types") != std::string::npos);
    REQUIRE(host.plugins()[0].version == "0.2.0");

    h.send(sc, 0, I(2));
    REQUIRE(sc_out.take() == std::vector{F(7.0)}); // new code: 2 * 3 + 1
    h.send(acc, 0, I(1));
    REQUIRE(acc_out.take() == std::vector{F(6.0)}); // the sum survived the reload
    REQUIRE(!h.error(hello));                       // the new type replaced the stub
    const auto hello_out = h.probe(hello, 0);
    h.bang(hello);
    REQUIRE(hello_out.take() == std::vector{Value::symbol("hello")});

    // a broken file keeps the old version
    {
        std::ofstream(file, std::ios::trunc) << "not a library";
    }
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + 4s);
    const auto failed = host.reload_changed(h.engine);
    REQUIRE(failed.size() == 1);
    REQUIRE(failed[0].find("reload failed") != std::string::npos);
    h.send(sc, 0, I(2));
    REQUIRE(sc_out.take() == std::vector{F(7.0)});

    std::filesystem::remove_all(dir);
}

TEST_CASE("the old library is unloaded once its last node is gone", "[plugin][v2]")
{
    const auto dir =
        std::filesystem::temp_directory_path() / ("hy-plugin-unload-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    const auto file = dir / "libexample.so";
    std::filesystem::copy_file(example, file, std::filesystem::copy_options::overwrite_existing);
    {
        Harness h(nodes_std::make_registry());
        plugin::Host host;
        REQUIRE(host.load(h.engine, file).has_value());
        const auto first = host.mapped_file(0);
        REQUIRE(sys::DynLib::is_mapped(first));
        h.add("example.scale");
        h.add("example.ticker");

        std::filesystem::copy_file(example_v2, file,
                                   std::filesystem::copy_options::overwrite_existing);
        std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + 2s);
        REQUIRE(host.reload_changed(h.engine).size() == 1);
        const auto second = host.mapped_file(0);
        REQUIRE(second != first);
        // every node was recreated from the new version and the factories replaced: the first
        // copy is gone from the process
        REQUIRE(!sys::DynLib::is_mapped(first));
        REQUIRE(sys::DynLib::is_mapped(second));
    }
    std::filesystem::remove_all(dir);
}
