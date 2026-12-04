// sigrok (port of rust:crates/hy-io-sigrok: the unit tests and tests/demo.rs on the `demo` driver;
// SKIP without sigrok-cli).
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_sigrok/sigrok.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
using namespace hy::io_sigrok;
using namespace std::chrono_literals;

namespace {

Registry registry()
{
    Registry r = nodes_std::make_registry();
    register_nodes(r);
    return r;
}

} // namespace

TEST_CASE("annotation lines", "[sigrok]")
{
    auto a = parse_annotation("1-106 uart-1: Frame error");
    REQUIRE((a->start == 1 && a->end == 106 && a->decoder.view() == "uart" &&
             a->text == "Frame error"));
    REQUIRE(parse_annotation("200-450 i2c-1: Address write: 50")->text == "Address write: 50");
    REQUIRE(!parse_annotation("garbage"));
}

TEST_CASE("supported drivers and decoders, for the inspector's lists", "[sigrok]")
{
    const std::string out = "Supported hardware drivers:\n"
                            "  demo                 Demo driver and pattern generator\n"
                            "  arachnid-labs-re-load-pro Arachnid Labs Re:load Pro\n"
                            "\n"
                            "Supported input formats:\n"
                            "  binary               Raw binary logic data\n"
                            "\n"
                            "Supported protocol decoders:\n"
                            "  i2c                  Inter-Integrated Circuit\n";
    const auto drivers = parse_supported(out, "Supported hardware drivers:");
    REQUIRE(drivers.size() == 2);
    REQUIRE(drivers[0] == Choice{"demo", "Demo driver and pattern generator"});
    REQUIRE(drivers[1].value == "arachnid-labs-re-load-pro");
    REQUIRE(parse_supported(out, "Supported protocol decoders:") ==
            std::vector<Choice>{{"i2c", "Inter-Integrated Circuit"}});
    // the registry offers them for the attributes of the node, with or without sigrok-cli
    Registry r = registry();
    const auto offered = r.choices("sigrok.capture");
    const auto has = [&](const char *param) {
        return std::ranges::any_of(
            offered, [&](const ParamChoices &p) { return p.param == param && !p.items.empty(); });
    };
    REQUIRE(has("@driver"));
    REQUIRE(has("@samplerate"));
    REQUIRE(has("@decoder"));
}

TEST_CASE("show output", "[sigrok]")
{
    const auto [rate, unit, chans] = parse_show("Samplerate: 1000000\nChannels: 3\n- D0: logic\n- "
                                                "D1: logic\n- A0: analog\nLogic unitsize: 1\n");
    REQUIRE(rate == 1e6);
    REQUIRE(unit == 1);
    REQUIRE(chans == std::vector<std::string>{"D0", "D1"});
}

TEST_CASE("capture arguments for DSLogic", "[sigrok]")
{
    Attrs attrs;
    attrs["driver"] = Value::symbol("dreamsourcelab-dslogic");
    attrs["channels"] = Value::list({Value::symbol("D0"), Value::symbol("D1")});
    attrs["samplerate"] = Value::from(10'000'000);
    attrs["trigger"] = Value::symbol("D0=r");
    attrs["config"] = Value::symbol("voltage_threshold=1.6-1.6");
    std::string joined;
    for (const auto &a : Config::from_attrs(attrs).capture_args("/tmp/x.sr"))
        joined += (joined.empty() ? "" : " ") + a;
    REQUIRE(joined ==
            "-d dreamsourcelab-dslogic -C D0,D1 --config "
            "samplerate=10000000:voltage_threshold=1.6-1.6 --samples 10000 -t D0=r -o /tmp/x.sr");
}

TEST_CASE("a demo capture with a decoder", "[sigrok]")
{
    HY_REQUIRE_PROGRAM(cli, "sigrok-cli");
    Engine e(registry(), ClockMode::Real);
    NodeDef def("sigrok.capture");
    def.attrs["driver"] = Value::symbol("demo");
    def.attrs["channels"] = Value::symbol("D0,D1,D2,D3");
    def.attrs["samples"] = Value::from(2000);
    def.attrs["decoder"] = Value::symbol("timing:data=D1");
    const NodeId n = e.add_node(def);
    const auto cap = testing::probe(e, n, 0);
    const auto ann = testing::probe(e, n, 1);
    e.send(PortRef{n, 0}, Value::bang());
    testing::wait_for(e, 20000ms, [&] { return !cap.is_empty() || e.node_error(n); });
    REQUIRE(e.node_error(n) == nullptr);
    const DigitalPtr d = *cap.values().front().get_if<DigitalPtr>();
    REQUIRE(d->sample_count() == 2000);
    REQUIRE(d->unit_size == 1);
    REQUIRE(d->samplerate == 1e6);
    REQUIRE(d->channels.size() == 4);
    REQUIRE(!(*d->annotations)->empty());
    const auto &lines = **ann.values().front().get_if<ListPtr>();
    REQUIRE(to_string(lines[0]).find("timing") != std::string::npos);
    REQUIRE(*e.node_status(n) == "2000 samples");
}

TEST_CASE("a bad driver is a node error", "[sigrok]")
{
    HY_REQUIRE_PROGRAM(cli, "sigrok-cli");
    Engine e(registry(), ClockMode::Real);
    NodeDef def("sigrok.capture");
    def.attrs["driver"] = Value::symbol("no-such-driver");
    const NodeId n = e.add_node(def);
    const auto status = testing::probe(e, n, 2);
    e.send(PortRef{n, 0}, Value::bang());
    testing::wait_for(e, 20000ms, [&] { return status.len() >= 2; });
    REQUIRE(status.values().back() == Value::symbol("error"));
    REQUIRE(e.node_error(n) != nullptr);
}
