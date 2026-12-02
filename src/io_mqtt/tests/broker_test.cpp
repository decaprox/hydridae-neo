// mqtt.pub -> broker -> mqtt.sub (07 §7: the test's own mini broker, no mosquitto needed).
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_mqtt/nodes.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "mini_broker.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

Registry registry()
{
    Registry r = nodes_std::make_registry();
    io_mqtt::register_nodes(r);
    return r;
}

} // namespace

TEST_CASE("mqtt: pub to sub with a wildcard, JSON payloads", "[mqtt]")
{
    test::MiniBroker broker;
    const std::string at = "@broker 127.0.0.1:" + std::to_string(broker.port());
    Engine e(registry(), ClockMode::Real);
    const NodeId sub = *e.add_node_text("mqtt.sub sensors/+/temp " + at);
    const NodeId pub = *e.add_node_text("mqtt.pub sensors/kitchen/temp " + at);
    const auto payload = testing::probe(e, sub, 0);
    const auto topic = testing::probe(e, sub, 1);
    const auto sub_status = testing::probe(e, sub, 2);
    const auto pub_status = testing::probe(e, pub, 0);
    REQUIRE(*e.node_status(sub) == "connecting");
    testing::run_until(e, 5000ms, [&] { return sub_status.len() >= 1 && pub_status.len() >= 1; });
    REQUIRE(sub_status.values().front() == Value::symbol("connected"));
    REQUIRE(*e.node_status(pub) == "connected");

    // the subscription is sent right after CONNACK: give it a moment to arrive
    testing::run_until(e, 100ms, [] { return false; });
    e.send(PortRef{pub, 0}, Value::from(21.5));
    e.send(PortRef{pub, 0}, Value::dict({{Symbol::intern("ok"), Value::from(true)}}));
    e.send(PortRef{pub, 1}, Value::symbol("sensors/hall/temp")); // right inlet: another topic
    e.send(PortRef{pub, 0}, Value::string("warm"));
    testing::run_until(e, 5000ms, [&] { return payload.len() >= 3; });
    REQUIRE(payload.values() ==
            std::vector{Value::from(21.5), Value::dict({{Symbol::intern("ok"), Value::from(true)}}),
                        Value::string("warm")});
    REQUIRE(topic.values() == std::vector{Value::symbol("sensors/kitchen/temp"),
                                          Value::symbol("sensors/kitchen/temp"),
                                          Value::symbol("sensors/hall/temp")});
}

TEST_CASE("mqtt: the password comes from the environment", "[mqtt]")
{
    test::MiniBroker broker;
    ::setenv("HYD_MQTT_PASSWORD", "s3cret", 1);
    Engine e(registry(), ClockMode::Real);
    const NodeId pub = *e.add_node_text("mqtt.pub t @user alice @broker 127.0.0.1:" +
                                        std::to_string(broker.port()));
    const auto st = testing::probe(e, pub, 0);
    testing::run_until(e, 5000ms, [&] { return st.len() >= 1; });
    ::unsetenv("HYD_MQTT_PASSWORD");
    REQUIRE(broker.last_credentials() == std::pair<std::string, std::string>{"alice", "s3cret"});
}

TEST_CASE("mqtt: an unreachable broker is an error; creation errors", "[mqtt]")
{
    // a port nothing listens on
    std::uint16_t dead = 0;
    {
        test::MiniBroker b;
        dead = b.port();
    }
    Engine e(registry(), ClockMode::Real);
    const NodeId sub = *e.add_node_text("mqtt.sub x @broker 127.0.0.1:" + std::to_string(dead));
    testing::run_until(e, 5000ms, [&] { return e.node_error(sub) != nullptr; });
    REQUIRE(e.node_error(sub)->starts_with("error: "));

    testing::Harness h(registry());
    REQUIRE(h.error(h.add("mqtt.sub"))->find("topic expected") != std::string::npos);
    REQUIRE(h.error(h.add("mqtt.sub t @qos 3"))->find("qos must be 0, 1 or 2, got 3") !=
            std::string::npos);
    REQUIRE(
        h.error(h.add("mqtt.pub t @broker host:port"))->find("bad broker port in `host:port`") !=
        std::string::npos);
}
