// The serial node through a socat pty pair (07 §7; skipped when socat is missing). Never opens a
// real port of the machine.
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QProcess>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_runtime/qt_io_runtime.hpp"
#include "hy/io_serial/framing.hpp"
#include "hy/io_serial/nodes.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

QCoreApplication &app()
{
    static int argc = 1;
    static char name[] = "serial_test";
    static char *argv[] = {name, nullptr};
    static QCoreApplication a(argc, argv);
    return a;
}

/// A socat pty pair; `a` for the node, `b` for the test.
struct PtyPair
{
    std::filesystem::path dir, a, b;
    QProcess socat;

    explicit PtyPair(const std::filesystem::path &socat_path)
    {
        dir = std::filesystem::temp_directory_path() / ("hy-serial-" + std::to_string(::getpid()));
        std::filesystem::create_directories(dir);
        a = dir / "a";
        b = dir / "b";
        socat.start(QString::fromStdString(socat_path.string()),
                    {QString::fromStdString("pty,raw,echo=0,link=" + a.string()),
                     QString::fromStdString("pty,raw,echo=0,link=" + b.string())});
        for (int i = 0; i < 200 && !(std::filesystem::exists(a) && std::filesystem::exists(b)); ++i)
            ::usleep(10'000);
    }
    ~PtyPair()
    {
        socat.kill();
        socat.waitForFinished(2000);
        std::filesystem::remove_all(dir);
    }
};

/// The test's end of the pair, raw, non-blocking reads with a timeout.
struct Peer
{
    int fd = -1;
    explicit Peer(const std::filesystem::path &p)
    {
        fd = ::open(p.c_str(), O_RDWR | O_NOCTTY);
        if (fd >= 0) {
            termios t{};
            ::tcgetattr(fd, &t);
            ::cfmakeraw(&t);
            ::tcsetattr(fd, TCSANOW, &t);
        }
    }
    ~Peer()
    {
        if (fd >= 0)
            ::close(fd);
    }
    void write(std::string_view s) const
    {
        REQUIRE(::write(fd, s.data(), s.size()) == ssize_t(s.size()));
    }
    std::string read_until(std::size_t n, std::chrono::milliseconds timeout = 3000ms) const
    {
        std::string got;
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (got.size() < n && std::chrono::steady_clock::now() < deadline) {
            pollfd p{fd, POLLIN, 0};
            if (::poll(&p, 1, 50) > 0) {
                char buf[256];
                const auto k = ::read(fd, buf, sizeof buf);
                if (k > 0)
                    got.append(buf, static_cast<std::size_t>(k));
            }
        }
        return got;
    }
};

Registry registry()
{
    Registry r = nodes_std::make_registry();
    io_serial::register_nodes(r);
    return r;
}

} // namespace

TEST_CASE("serial: lines both ways through a pty pair", "[serial]")
{
    HY_REQUIRE_PROGRAM(socat, "socat");
    app();
    PtyPair pair(socat);
    REQUIRE(std::filesystem::exists(pair.a));
    Peer peer(pair.b);
    REQUIRE(peer.fd >= 0);

    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    NodeDef def("serial");
    def.args = {Value::string(pair.a.string())};
    const NodeId n = e.add_node(def);
    const auto lines = testing::probe(e, n, 0);
    const auto status = testing::probe(e, n, 1);
    testing::run_until(e, 3000ms, [&] { return status.len() >= 1; });
    REQUIRE(status.values().front() == Value::symbol("open"));
    REQUIRE(*e.node_status(n) == "open");

    peer.write("temp=21.5\r\nhum=40\n");
    e.send(PortRef{n, 0}, Value::symbol("ping"));
    testing::run_until(e, 3000ms, [&] { return lines.len() >= 2; });
    REQUIRE(lines.values() == std::vector{Value::string("temp=21.5"), Value::string("hum=40")});
    REQUIRE(peer.read_until(5) == "ping\n");

    // a list of byte values, the eol appended
    e.send(PortRef{n, 0}, Value::list({Value::from(65), Value::from(66)}));
    testing::run_until(e, 200ms, [] { return false; });
    REQUIRE(peer.read_until(3) == "AB\n");
    e.send(PortRef{n, 0}, Value::list({Value::from(300)}));
    testing::run_until(e, 50ms, [] { return false; });
    REQUIRE(e.node_error(n));
    REQUIRE(*e.node_error(n) == "byte out of range: 300");
}

TEST_CASE("serial: cobs frames in and out", "[serial]")
{
    HY_REQUIRE_PROGRAM(socat, "socat");
    app();
    PtyPair pair(socat);
    Peer peer(pair.b);
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    NodeDef def("serial");
    def.args = {Value::string(pair.a.string())};
    def.attrs["framing"] = Value::symbol("cobs");
    const NodeId n = e.add_node(def);
    const auto frames = testing::probe(e, n, 0);
    const auto status = testing::probe(e, n, 1);
    testing::run_until(e, 3000ms, [&] { return status.len() >= 1; });

    const io_serial::Bytes payload = {1, 0, 2};
    const io_serial::Bytes enc = io_serial::cobs_encode(payload);
    peer.write(std::string(enc.begin(), enc.end()));
    testing::run_until(e, 3000ms, [&] { return frames.len() >= 1; });
    REQUIRE(frames.values() == std::vector{Value::bytes(payload)});

    e.send(PortRef{n, 0}, Value::bytes({7, 0}));
    testing::run_until(e, 200ms, [] { return false; });
    const io_serial::Bytes want = io_serial::cobs_encode(io_serial::Bytes{7, 0});
    REQUIRE(peer.read_until(want.size()) == std::string(want.begin(), want.end()));
}

TEST_CASE("serial: a missing port is an error and is retried", "[serial]")
{
    app();
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    NodeDef def("serial");
    def.args = {Value::string("/nonexistent/ttyHY0")};
    const NodeId n = e.add_node(def);
    const auto status = testing::probe(e, n, 1);
    testing::run_until(e, 3000ms, [&] { return status.len() >= 1; });
    REQUIRE(status.values().front() == Value::symbol("error"));
    REQUIRE(e.node_error(n));
    REQUIRE(e.node_error(n)->starts_with("error: /nonexistent/ttyHY0: "));
}

TEST_CASE("serial: creation errors", "[serial]")
{
    testing::Harness h(registry());
    REQUIRE(h.error(h.add("serial")) ==
            "cannot create `serial`: port path expected, e.g. /dev/ttyUSB0");
    const NodeId bad = h.add("serial /dev/x @framing lines");
    REQUIRE(h.error(bad)->find("unknown framing `lines`") != std::string::npos);
    const NodeId ports = h.add("serial.ports");
    const auto out = h.probe(ports, 0);
    h.bang(ports);
    REQUIRE(out.len() == 1);
    REQUIRE(out.values()[0].get_if<ListPtr>());
}
