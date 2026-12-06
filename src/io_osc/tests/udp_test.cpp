// OSC send -> receive over localhost UDP; bundle time tags delay delivery (port of
// rust:crates/hy-io-osc/tests/udp.rs).
#include <QCoreApplication>
#include <QUdpSocket>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_osc/codec.hpp"
#include "hy/io_osc/nodes.hpp"
#include "hy/io_runtime/qt_io_runtime.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

QCoreApplication &app()
{
    static int argc = 1;
    static char name[] = "osc_test";
    static char *argv[] = {name, nullptr};
    // never destroyed: at exit it would outlive Qt Network's own objects, and Qt 6.8 crashes in
    // its destructor (a signal to an object already gone)
    static auto *a = new QCoreApplication(argc, argv);
    return *a;
}

std::uint16_t free_port()
{
    QUdpSocket s;
    s.bind(QHostAddress::LocalHost, 0);
    return s.localPort();
}

Registry registry()
{
    Registry r = nodes_std::make_registry();
    io_osc::register_nodes(r);
    return r;
}

NodeId add_recv(Engine &e, std::uint16_t port)
{
    NodeDef recv("osc.recv");
    recv.args = {Value::from(int{port})};
    recv.attrs["bind"] = Value::symbol("127.0.0.1");
    return e.add_node(recv);
}

} // namespace

TEST_CASE("osc: loopback through route", "[osc]")
{
    app();
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const std::uint16_t port = free_port();
    const NodeId rx = add_recv(e, port);
    const NodeId route = *e.add_node_text("route /fader/1");
    REQUIRE(e.connect(PortRef{rx, 0}, PortRef{route, 0}).has_value());
    const auto got = testing::probe(e, route, 0);
    NodeDef send("osc.send");
    send.args = {Value::symbol("127.0.0.1"), Value::from(int{port})};
    const NodeId tx = e.add_node(send);
    REQUIRE(*e.node_status(tx) == "to 127.0.0.1:" + std::to_string(port));
    testing::wait_for(e, 3000ms, [&] { return e.node_status(rx) != nullptr; });
    REQUIRE(*e.node_status(rx) == "listening on 127.0.0.1:" + std::to_string(port));
    e.send(PortRef{tx, 0}, Value::list({Value::symbol("/fader/1"), Value::from(0.25)}));
    testing::wait_for(e, 3000ms, [&] { return !got.is_empty(); });
    REQUIRE(got.values() == std::vector{Value::from(0.25)});

    // the right inlet changes the target; a bad one is an error
    e.send(PortRef{tx, 1}, Value::symbol("no.such.host.invalid:1"));
    testing::wait_for(e, 2000ms, [&] { return e.node_error(tx) != nullptr; });
    REQUIRE(*e.node_error(tx) == "cannot resolve no.such.host.invalid:1");
}

TEST_CASE("osc: bundle time tags delay delivery", "[osc]")
{
    app();
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const std::uint16_t port = free_port();
    const NodeId rx = add_recv(e, port);
    const auto got = testing::probe(e, rx, 0);
    testing::wait_for(e, 3000ms, [&] { return e.node_status(rx) != nullptr; });

    QUdpSocket sock;
    const auto at = Timestamp::now().add_nanos(300'000'000);
    const io_osc::Bytes later = *io_osc::encode(Value::symbol("/later"));
    const io_osc::Bytes bundle =
        io_osc::encode_bundle(io_osc::wall_to_timetag(at), std::vector<io_osc::Bytes>{later});
    const io_osc::Bytes now = *io_osc::encode(Value::symbol("/now"));
    sock.writeDatagram(reinterpret_cast<const char *>(bundle.data()),
                       static_cast<qint64>(bundle.size()), QHostAddress::LocalHost, port);
    sock.writeDatagram(reinterpret_cast<const char *>(now.data()), static_cast<qint64>(now.size()),
                       QHostAddress::LocalHost, port);
    testing::wait_for(e, 3000ms, [&] { return got.len() >= 2; });
    REQUIRE(got.values() == std::vector{Value::list({Value::symbol("/now")}),
                                        Value::list({Value::symbol("/later")})});
    const auto t = got.times_ms();
    REQUIRE(t[1] - t[0] > 200.0);
}

TEST_CASE("osc: a garbage datagram is a node error; creation errors", "[osc]")
{
    app();
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const std::uint16_t port = free_port();
    const NodeId rx = add_recv(e, port);
    testing::wait_for(e, 3000ms, [&] { return e.node_status(rx) != nullptr; });
    QUdpSocket sock;
    sock.writeDatagram("junk", 4, QHostAddress::LocalHost, port);
    testing::wait_for(e, 3000ms, [&] { return e.node_error(rx) != nullptr; });
    REQUIRE(e.node_error(rx)->starts_with("bad OSC packet: "));

    testing::Harness h(registry());
    REQUIRE(h.error(h.add("osc.recv"))->find("port expected") != std::string::npos);
    REQUIRE(h.error(h.add("osc.send"))->find("host expected") != std::string::npos);
    REQUIRE(h.error(h.add("osc.send localhost"))->find("port expected") != std::string::npos);
}
