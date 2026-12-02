// Loopback through the system "Midi Through" port (07 §7; SKIP without it).
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_midi/nodes.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
using namespace std::chrono_literals;

TEST_CASE("note and cc through Midi Through", "[midi]")
{
    const auto ports = io_midi::input_ports();
    if (!ports || std::ranges::none_of(*ports, [](const std::string &n) {
            return n.find("Midi Through") != std::string::npos;
        }))
        HY_SKIP("no Midi Through port (modprobe snd-seq-dummy)");
    Registry r = nodes_std::make_registry();
    io_midi::register_nodes(r);
    Engine e(std::move(r), ClockMode::Real);
    const NodeId in = *e.add_node_text("midiin through");
    const NodeId parse = *e.add_node_text("midiparse");
    const NodeId out = *e.add_node_text("midiout through");
    REQUIRE(e.connect(PortRef{in, 0}, PortRef{parse, 0}).has_value());
    REQUIRE(e.node_error(in) == nullptr);
    REQUIRE(e.node_error(out) == nullptr);
    REQUIRE(e.node_status(in)->starts_with("in: "));
    const auto notes = testing::probe(e, parse, 0);
    const auto ccs = testing::probe(e, parse, 1);
    e.send(PortRef{out, 0},
           Value::list({Value::symbol("note"), Value::from(60), Value::from(100), Value::from(2)}));
    e.send(PortRef{out, 0}, Value::list({Value::symbol("cc"), Value::from(7), Value::from(42)}));
    testing::run_until(e, 3000ms, [&] { return !ccs.is_empty(); });
    REQUIRE(notes.values() ==
            std::vector{Value::list({Value::from(60), Value::from(100), Value::from(2)})});
    REQUIRE(ccs.values() ==
            std::vector{Value::list({Value::from(7), Value::from(42), Value::from(1)})});

    const NodeId none = *e.add_node_text("midiin no-such-port-xyz");
    REQUIRE(*e.node_error(none) == "no MIDI input port matching `no-such-port-xyz`");
}
