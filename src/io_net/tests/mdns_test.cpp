// mdns.advertise -> mdns.browse on this machine (07 §7: SKIP when multicast does not loop back).
#include <unistd.h>

#include <QCoreApplication>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_net/nodes.hpp"
#include "hy/io_runtime/qt_io_runtime.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

QCoreApplication &app()
{
    static int argc = 1;
    static char name[] = "mdns_test";
    static char *argv[] = {name, nullptr};
    // never destroyed: at exit it would outlive Qt Network's own objects, and Qt 6.8 crashes in
    // its destructor (a signal to an object already gone)
    static auto *a = new QCoreApplication(argc, argv);
    return *a;
}

} // namespace

TEST_CASE("mdns: advertise and browse, then goodbye", "[mdns]")
{
    app();
    Registry r = nodes_std::make_registry();
    io_net::register_nodes(r);
    io::QtIoRuntime rt;
    Engine e(std::move(r), ClockMode::Real);
    e.set_runtime(&rt);
    const std::string name = "hy-test-" + std::to_string(::getpid());
    const std::string type = "_hytest" + std::to_string(::getpid() % 1000) + "._udp";
    const NodeId adv =
        *e.add_node_text("mdns.advertise " + type + " " + name + " 9000 role=engine");
    REQUIRE(*e.node_status(adv) == "advertising " + type + ".local. on port 9000");
    const NodeId b = *e.add_node_text("mdns.browse " + type);
    REQUIRE(*e.node_status(b) == "browsing " + type + ".local.");
    const auto found = testing::probe(e, b, 0);
    const auto removed = testing::probe(e, b, 1);
    testing::wait_for(e, 10000ms, [&] { return !found.is_empty(); });
    if (found.is_empty())
        HY_SKIP("no mDNS on this machine (multicast does not loop back)");
    const Value d = found.values().front();
    const auto &dict = **d.get_if<DictPtr>();
    REQUIRE(dict.at(Symbol::intern("port")) == Value::from(9000));
    REQUIRE(dict.at(Symbol::intern("name")) == Value::string(name + "." + type + ".local."));
    REQUIRE(dict.at(Symbol::intern("host")) == Value::string(name + ".local."));
    REQUIRE(!(*dict.at(Symbol::intern("addresses")).get_if<ListPtr>())->empty());
    const auto &txt = **dict.at(Symbol::intern("txt")).get_if<DictPtr>();
    REQUIRE(txt.at(Symbol::intern("role")) == Value::string("engine"));

    // removing the advertiser says goodbye
    REQUIRE(e.remove_node(adv).has_value());
    testing::wait_for(e, 5000ms, [&] { return !removed.is_empty(); });
    REQUIRE(removed.values() == std::vector{Value::string(name + "." + type + ".local.")});
}

TEST_CASE("mdns: creation errors", "[mdns]")
{
    Registry r = nodes_std::make_registry();
    io_net::register_nodes(r);
    testing::Harness h(std::move(r));
    REQUIRE(h.error(h.add("mdns.browse"))->find("service type expected, e.g. _osc._udp") !=
            std::string::npos);
    REQUIRE(h.error(h.add("mdns.advertise _x._udp"))->find("instance name expected") !=
            std::string::npos);
    REQUIRE(h.error(h.add("mdns.advertise _x._udp box"))->find("port expected") !=
            std::string::npos);
}
