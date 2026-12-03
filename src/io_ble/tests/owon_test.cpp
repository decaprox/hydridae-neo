// OWON packets (port of the tests of rust:crates/hy-io-ble/src/owon.rs) and the nodes without a
// meter (no Bluetooth is touched: autoconnect is off).
#include <cmath>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_ble/nodes.hpp"
#include "hy/io_ble/owon.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::io_ble;

namespace {

std::vector<std::uint8_t> packet(unsigned w0, unsigned w2, unsigned flags = 0)
{
    return {static_cast<std::uint8_t>(w0),    static_cast<std::uint8_t>(w0 >> 8),
            static_cast<std::uint8_t>(flags), static_cast<std::uint8_t>(flags >> 8),
            static_cast<std::uint8_t>(w2),    static_cast<std::uint8_t>(w2 >> 8)};
}

} // namespace

TEST_CASE("known packets", "[owon]")
{
    const std::vector<std::uint8_t> p1{0x22, 0xf1, 0x04, 0x00, 0x9f, 0x11};
    auto r = decode(p1);
    REQUIRE(r->function == Function::Ohms);
    REQUIRE(std::abs(r->value - 45.11) < 1e-9);
    REQUIRE(r->display == "45.11 Ω");
    REQUIRE(r->flags == 0x0004);
    const std::vector<std::uint8_t> p2{34, 240, 4, 0, 0, 0};
    r = decode(p2);
    REQUIRE((r->function == Function::DcVolts && r->value == 0.0));
    REQUIRE(r->display == "0.00 V");
}

TEST_CASE("prefixes, sign and overload", "[owon]")
{
    auto r = decode(packet((3u << 3) | 1, 0x8000 | 1234));
    REQUIRE(std::abs(r->value + 0.1234) < 1e-12);
    REQUIRE(r->display == "-123.4 mV");
    r = decode(packet((4u << 6) | (5u << 3) | 2, 0x7fff));
    REQUIRE((r->overload && std::isinf(r->value)));
    REQUIRE(r->display == "OL kΩ");
}

TEST_CASE("garbage is rejected", "[owon]")
{
    const std::vector<std::uint8_t> short_packet{1, 2, 3};
    REQUIRE(!decode(short_packet));
    REQUIRE(!decode(packet(15u << 6, 0)));
}

TEST_CASE("the nodes come up without a meter", "[owon]")
{
    Registry r = nodes_std::make_registry();
    register_nodes(r);
    testing::Harness h(std::move(r));
    const NodeId n = h.add("ow18b @autoconnect 0");
    REQUIRE(!h.error(n));
    REQUIRE(h.engine.ports(n)->outlets.size() == 3);
    h.send(n, 0, Value::from(5));
    REQUIRE(h.error(n) == "expected connect or bang, got `5`");
    REQUIRE(!h.error(h.add("ble.scan 2")));
}
