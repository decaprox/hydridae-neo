// A fake SCPI power supply on localhost (port of rust:crates/hy-io-scpi/tests/fake.rs), plus a
// timeout, a closed connection, resources and answers.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QCoreApplication>
#include <atomic>
#include <cstdio>
#include <thread>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_runtime/qt_io_runtime.hpp"
#include "hy/io_scpi/scpi.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

QCoreApplication &app()
{
    static int argc = 1;
    static char name[] = "scpi_test";
    static char *argv[] = {name, nullptr};
    static QCoreApplication a(argc, argv);
    return a;
}

/// Answers *IDN?, VOLT n, MEAS:VOLT?, MEAS:ALL?; ignores SLOW?; BYE closes the connection.
class FakePsu
{
public:
    FakePsu()
    {
        fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(fd_, reinterpret_cast<sockaddr *>(&a), sizeof a);
        ::listen(fd_, 4);
        socklen_t len = sizeof a;
        ::getsockname(fd_, reinterpret_cast<sockaddr *>(&a), &len);
        port_ = ntohs(a.sin_port);
        thread_ = std::thread([this] { run(); });
    }
    ~FakePsu()
    {
        stop_ = true;
        thread_.join();
        ::close(fd_);
    }
    std::uint16_t port() const { return port_; }
    int connections() const { return connections_; }

private:
    void run()
    {
        while (!stop_) {
            pollfd p{fd_, POLLIN, 0};
            if (::poll(&p, 1, 50) <= 0)
                continue;
            const int c = ::accept(fd_, nullptr, nullptr);
            if (c < 0)
                continue;
            ++connections_;
            serve(c);
            ::close(c);
        }
    }
    void serve(int c)
    {
        std::string buf;
        while (!stop_) {
            pollfd p{c, POLLIN, 0};
            if (::poll(&p, 1, 50) <= 0)
                continue;
            char tmp[256];
            const auto n = ::recv(c, tmp, sizeof tmp, 0);
            if (n <= 0)
                return;
            buf.append(tmp, static_cast<std::size_t>(n));
            for (auto nl = buf.find('\n'); nl != std::string::npos; nl = buf.find('\n')) {
                const std::string l = buf.substr(0, nl);
                buf.erase(0, nl + 1);
                std::string answer;
                if (l == "*IDN?")
                    answer = "FAKE,PSU-1,123,0.1";
                else if (l.starts_with("VOLT "))
                    volt_ = std::stod(l.substr(5));
                else if (l == "MEAS:VOLT?")
                    answer = fmt(volt_);
                else if (l == "MEAS:ALL?")
                    answer = fmt(volt_) + ",0.250";
                else if (l == "SLOW?")
                    continue; // never answers
                else if (l == "BYE")
                    return;
                else
                    answer = "-113,\"Undefined header\"";
                if (!answer.empty()) {
                    answer += "\n";
                    ::send(c, answer.data(), answer.size(), MSG_NOSIGNAL);
                }
            }
        }
    }
    static std::string fmt(double v)
    {
        char b[32];
        std::snprintf(b, sizeof b, "%.3f", v);
        return b;
    }

    int fd_ = -1;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> connections_{0};
    double volt_ = 0;
    std::thread thread_;
};

Registry registry()
{
    Registry r = nodes_std::make_registry();
    io_scpi::register_nodes(r);
    return r;
}

} // namespace

TEST_CASE("answers, resources, durations", "[scpi]")
{
    using io_scpi::parse_answer;
    REQUIRE(parse_answer("+1.2340E+01\n") == Value::from(12.34));
    REQUIRE(parse_answer("1.5,2,-3") ==
            Value::list({Value::from(1.5), Value::from(2.0), Value::from(-3.0)}));
    REQUIRE(parse_answer("\"RIGOL,DP832\"") == Value::string("RIGOL,DP832"));
    REQUIRE(parse_answer("-113,\"Undefined header\"") == Value::string("-113,\"Undefined header"));
    REQUIRE(*io_scpi::parse_resource("tcp:10.0.0.5") ==
            io_scpi::Resource{io_scpi::Tcp{"10.0.0.5", 5025}});
    REQUIRE(*io_scpi::parse_resource("tcp:10.0.0.5:5555") ==
            io_scpi::Resource{io_scpi::Tcp{"10.0.0.5", 5555}});
    REQUIRE(*io_scpi::parse_resource("usbtmc:/dev/usbtmc0") ==
            io_scpi::Resource{io_scpi::Usbtmc{"/dev/usbtmc0"}});
    REQUIRE(io_scpi::parse_resource("gpib:1").error() ==
            "unknown resource `gpib:1`: use tcp:host[:port] or usbtmc:/dev/usbtmc0");
    REQUIRE(io_scpi::duration_text(2000ms) == "2s");
    REQUIRE(io_scpi::duration_text(300ms) == "300ms");
    REQUIRE(io_scpi::duration_text(1500ms) == "1.5s");
}

TEST_CASE("scpi: queries in order, identity in the status", "[scpi]")
{
    app();
    FakePsu psu;
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const NodeId n = *e.add_node_text("scpi tcp:127.0.0.1:" + std::to_string(psu.port()));
    const auto out = testing::probe(e, n, 0);
    const auto queries = testing::probe(e, n, 1);
    for (const char *cmd : {"VOLT 5", "MEAS:VOLT?", "MEAS:ALL?"})
        e.send(PortRef{n, 0}, Value::string(cmd));
    testing::run_until(e, 5000ms, [&] { return out.len() >= 2; });
    REQUIRE(out.values() ==
            std::vector{Value::from(5.0), Value::list({Value::from(5.0), Value::from(0.25)})});
    REQUIRE(queries.values() ==
            std::vector{Value::string("MEAS:VOLT?"), Value::string("MEAS:ALL?")});
    REQUIRE(*e.node_status(n) == "FAKE,PSU-1,123,0.1");
}

TEST_CASE("scpi: a query without an answer times out; the next command reconnects", "[scpi]")
{
    app();
    FakePsu psu;
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const NodeId n =
        *e.add_node_text("scpi tcp:127.0.0.1:" + std::to_string(psu.port()) + " @timeout 300");
    const auto out = testing::probe(e, n, 0);
    e.send(PortRef{n, 0}, Value::string("SLOW?"));
    testing::run_until(e, 5000ms, [&] { return e.node_error(n) != nullptr; });
    REQUIRE(*e.node_error(n) == "`SLOW?`: no answer within 300ms");
    REQUIRE(*e.node_status(n) == "disconnected");
    e.send(PortRef{n, 0}, Value::string("MEAS:VOLT?"));
    testing::run_until(e, 5000ms, [&] { return !out.is_empty(); });
    REQUIRE(out.values() == std::vector{Value::from(0.0)});
    REQUIRE(e.node_error(n) == nullptr);
    REQUIRE(psu.connections() == 2);
}

TEST_CASE("scpi: errors", "[scpi]")
{
    app();
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const NodeId n = *e.add_node_text("scpi tcp:127.0.0.1:1"); // nothing listens on port 1
    e.send(PortRef{n, 0}, Value::string("*RST"));
    testing::run_until(e, 6000ms, [&] { return e.node_error(n) != nullptr; });
    REQUIRE(e.node_error(n)->starts_with("connect 127.0.0.1:1: "));

    const NodeId u = *e.add_node_text("scpi usbtmc:/nonexistent/usbtmc9");
    e.send(PortRef{u, 0}, Value::string("*IDN?"));
    testing::run_until(e, 3000ms, [&] { return e.node_error(u) != nullptr; });
    REQUIRE(e.node_error(u)->starts_with("/nonexistent/usbtmc9: "));
    e.send(PortRef{u, 0}, Value::from(1.0));
    REQUIRE(*e.node_error(u) == "expected an SCPI command, got float");

    testing::Harness h(registry());
    REQUIRE(h.error(h.add("scpi"))->find("resource expected") != std::string::npos);
    REQUIRE(h.error(h.add("scpi gpib:1"))->find("unknown resource") != std::string::npos);
}
