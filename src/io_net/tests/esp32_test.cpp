// Acceptance of M9 (09 §2): examples/esp32.hyp on loopback with a fake ESP32 that speaks through
// the firmware's own OSC code (firmware/esp32/HydridaeLink/src/OscMessage.cpp): sensor messages
// reach the chart and the display, the ESP32 is found via mDNS and the LED toggle reaches it.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QCoreApplication>
#include <fstream>
#include <sstream>

#include "OscMessage.h"
#include "catch_amalgamated.hpp"
#include "hy/core/patch.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_net/nodes.hpp"
#include "hy/io_osc/nodes.hpp"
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
    // never destroyed: at exit it would outlive Qt Network's own objects, and Qt 6.8 crashes in
    // its destructor (a signal to an object already gone)
    static auto *a = new QCoreApplication(argc, argv);
    return *a;
}

/// The ESP32's UDP socket: sends to the engine, receives what the engine sends back.
struct FakeEsp32
{
    int fd = -1;
    std::uint16_t port = 0;
    FakeEsp32()
    {
        fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        ::bind(fd, reinterpret_cast<sockaddr *>(&a), sizeof a);
        socklen_t len = sizeof a;
        ::getsockname(fd, reinterpret_cast<sockaddr *>(&a), &len);
        port = ntohs(a.sin_port);
    }
    ~FakeEsp32() { ::close(fd); }
    void send(const OscMessage &m, std::uint16_t to) const
    {
        std::uint8_t buf[256];
        const std::size_t n = m.encode(buf, sizeof buf);
        REQUIRE(n > 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(to);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::sendto(fd, buf, n, 0, reinterpret_cast<sockaddr *>(&a), sizeof a);
    }
    std::optional<OscMessage> receive(std::chrono::milliseconds timeout) const
    {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, static_cast<int>(timeout.count())) <= 0)
            return std::nullopt;
        std::uint8_t buf[512];
        const auto n = ::recv(fd, buf, sizeof buf, 0);
        OscMessage m;
        if (n <= 0 || !m.decode(buf, static_cast<std::size_t>(n)))
            return std::nullopt;
        return m;
    }
};

} // namespace

TEST_CASE("examples/esp32.hyp works on loopback", "[esp32][acceptance]")
{
    app();
    Registry r = nodes_std::make_registry();
    io_osc::register_nodes(r);
    io_net::register_nodes(r);
    io::QtIoRuntime rt;
    Engine e(std::move(r), ClockMode::Real);
    e.set_runtime(&rt);

    std::ifstream f(std::string(HY_SOURCE_DIR) + "/examples/esp32.hyp");
    std::stringstream text;
    text << f.rdbuf();
    auto patch = Patch::from_json_str(text.str());
    REQUIRE(patch.has_value());
    REQUIRE(e.load(std::move(*patch)).problems.empty());
    const NodeId recv{2}, route{3}, send{13}, toggle{14}, browse{6};
    const auto adc = testing::probe(e, route, 0);
    const auto volts = testing::probe(e, route, 1);
    testing::wait_for(e, 3000ms, [&] { return e.node_status(recv) || e.node_error(recv); });
    if (e.node_error(recv))
        HY_SKIP("UDP port 9000 is taken: " + *e.node_error(recv));

    // the ESP32 sends its readings
    FakeEsp32 esp;
    esp.send(OscMessage("/sensor-1/adc").add(2048), 9000);
    esp.send(OscMessage("/sensor-1/volts").add(1.65f), 9000);
    testing::wait_for(e, 3000ms, [&] { return adc.len() >= 1 && volts.len() >= 1; });
    REQUIRE(adc.values() == std::vector{Value::from(2048)});
    REQUIRE(std::abs(*volts.values().front().as_f64() - 1.65) < 1e-6);

    // the ESP32 announces itself; the patch finds it and sends the LED state there
    NodeDef adv("mdns.advertise");
    adv.args = {Value::symbol("_osc._udp"),
                Value::symbol("esp32-fake-" + std::to_string(::getpid())),
                Value::from(int{esp.port})};
    e.add_node(adv);
    const std::string suffix = ":" + std::to_string(esp.port);
    testing::wait_for(e, 10000ms, [&] {
        const std::string *s = e.node_status(send);
        return s && s->ends_with(suffix);
    });
    if (!e.node_status(send)->ends_with(suffix))
        HY_SKIP("no mDNS on this machine (multicast does not loop back)");
    REQUIRE(!e.node_error(browse));

    e.send(PortRef{toggle, 0}, Value::from(1));
    std::optional<OscMessage> led;
    for (int i = 0; i < 50 && !led; ++i) {
        testing::run_until(e, 20ms, [] { return false; });
        led = esp.receive(10ms);
    }
    REQUIRE(led.has_value());
    REQUIRE(std::string(led->address.c_str()) == "/led");
    REQUIRE(led->getInt(0) == 1);
}
