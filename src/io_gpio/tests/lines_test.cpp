// Read-only: list GPIO lines (never requests a line on the test machine; 07 §7).
#include <filesystem>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_gpio/nodes.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy_test_skip.hpp"

using namespace hy;

TEST_CASE("gpio.lines lists the lines of the chips", "[gpio]")
{
    Registry r = nodes_std::make_registry();
    io_gpio::register_nodes(r);
    testing::Harness h(std::move(r));
    const NodeId n = h.add("gpio.lines");
    const auto out = h.probe(n, 0);
    h.bang(n);
    if (h.error(n))
        HY_SKIP("no accessible GPIO chip here (" + *h.error(n) + ")");
    const auto &lines = **out.values().front().get_if<ListPtr>();
    if (lines.empty())
        HY_SKIP("no /dev/gpiochip* on this machine");
    const auto &first = **lines[0].get_if<DictPtr>();
    REQUIRE(first.contains(Symbol::intern("offset")));
    REQUIRE(first.contains(Symbol::intern("chip")));
    REQUIRE(h.engine.node_status(n)->ends_with(" lines"));
}

TEST_CASE("gpio: a missing chip is a node error; creation errors", "[gpio]")
{
    Registry r = nodes_std::make_registry();
    io_gpio::register_nodes(r);
    testing::Harness h(std::move(r));
    const NodeId bad = h.add("gpio.in nochip 3");
    REQUIRE(h.error(bad)->starts_with("/dev/nochip"));
    REQUIRE(h.error(h.add("gpio.in"))->find("chip expected") != std::string::npos);
    REQUIRE(h.error(h.add("gpio.out gpiochip0"))->find("line expected") != std::string::npos);
    REQUIRE(h.error(h.add("gpio.in gpiochip0 1 @bias sideways"))->find("unknown bias `sideways`") !=
            std::string::npos);
    REQUIRE(io_gpio::chip_path("gpiochip1") == "/dev/gpiochip1");
    REQUIRE(io_gpio::chip_path("/dev/x") == "/dev/x");
}
