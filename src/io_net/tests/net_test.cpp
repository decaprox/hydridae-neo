// http.server <-> http.request, a timeout, ws.client echo and reconnection, bodies (port of
// rust:crates/hy-io-net/tests/net.rs and the unit test of its lib.rs).
#include <condition_variable>
#include <mutex>

#include <QCoreApplication>
#include <QPointer>
#include <QTcpServer>
#include <QWebSocket>
#include <QWebSocketServer>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_net/body.hpp"
#include "hy/io_net/nodes.hpp"
#include "hy/io_runtime/qt_io_runtime.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

QCoreApplication &app()
{
    static int argc = 1;
    static char name[] = "net_test";
    static char *argv[] = {name, nullptr};
    // never destroyed: at exit it would outlive Qt Network's own objects, and Qt 6.8 crashes in
    // its destructor (a signal to an object already gone)
    static auto *a = new QCoreApplication(argc, argv);
    return *a;
}

std::uint16_t free_port()
{
    QTcpServer s;
    s.listen(QHostAddress::LocalHost, 0);
    return s.serverPort();
}

Registry registry()
{
    Registry r = nodes_std::make_registry();
    io_net::register_nodes(r);
    return r;
}

/// A WebSocket echo server (text messages) on a thread of its own.
class Echo
{
public:
    explicit Echo(std::uint16_t port)
        : port_(port)
    {
        start();
    }
    ~Echo() { stop(); }
    void start()
    {
        run([this] {
            server_ = new QWebSocketServer("echo", QWebSocketServer::NonSecureMode);
            server_->listen(QHostAddress::LocalHost, port_);
            QObject::connect(server_, &QWebSocketServer::newConnection, [this] {
                while (QWebSocket *c = server_->nextPendingConnection()) {
                    QObject::connect(c, &QWebSocket::textMessageReceived,
                                     [c](const QString &t) { c->sendTextMessage(t); });
                    QObject::connect(c, &QWebSocket::disconnected, c, &QObject::deleteLater);
                    clients_.push_back(c);
                }
            });
        });
    }
    void stop()
    {
        run([this] {
            for (const QPointer<QWebSocket> &c : clients_)
                delete c.data(); // null if it already went (deleteLater on disconnect)
            clients_.clear();
            delete server_;
            server_ = nullptr;
        });
    }

private:
    void run(std::move_only_function<void()> fn)
    {
        std::mutex m;
        std::condition_variable cv;
        bool done = false;
        rt_.post([&] {
            fn();
            std::lock_guard l(m);
            done = true;
            cv.notify_all();
        });
        std::unique_lock l(m);
        cv.wait(l, [&] { return done; });
    }
    std::uint16_t port_;
    io::QtIoRuntime rt_;
    QWebSocketServer *server_ = nullptr;
    std::vector<QPointer<QWebSocket>> clients_;
};

} // namespace

TEST_CASE("bodies", "[net]")
{
    const auto b = [](std::string_view s) { return io_net::Bytes(s.begin(), s.end()); };
    REQUIRE(io_net::decode_body(b(R"({"a":1})")) ==
            Value::dict({{Symbol::intern("a"), Value::from(1)}}));
    REQUIRE(io_net::decode_body(b("hello")) == Value::string("hello"));
    REQUIRE(*io_net::encode_body(Value::from(2.5)) == io_net::Body{b("2.5"), true});
    REQUIRE(*io_net::encode_body(Value::symbol("on")) == io_net::Body{b("on"), false});
    REQUIRE(*io_net::encode_body(Value::bang()) == io_net::Body{b("null"), true});
}

TEST_CASE("http.server and http.request", "[net]")
{
    app();
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const std::uint16_t port = free_port();
    const NodeId server =
        *e.add_node_text("http.server " + std::to_string(port) + " @bind 127.0.0.1");
    const auto posted = testing::probe(e, server, 0);
    const auto paths = testing::probe(e, server, 1);
    const auto methods = testing::probe(e, server, 2);
    e.send(PortRef{server, 0}, Value::from(21.5)); // served to GET
    testing::wait_for(e, 3000ms, [&] { return e.node_status(server) != nullptr; });
    REQUIRE(*e.node_status(server) == "listening on 127.0.0.1:" + std::to_string(port));

    const std::string url = "http://127.0.0.1:" + std::to_string(port) + "/sensor";
    NodeDef gd("http.request");
    gd.args = {Value::string(url)};
    const NodeId get = e.add_node(gd);
    const auto body = testing::probe(e, get, 0);
    const auto code = testing::probe(e, get, 1);
    e.send(PortRef{get, 0}, Value::bang());
    REQUIRE(*e.node_status(get) == "GET \xe2\x80\xa6");
    const NodeId post = e.add_node(gd);
    e.send(PortRef{post, 0}, Value::list({Value::from(1), Value::from(2)}));
    testing::wait_for(e, 10000ms, [&] { return !body.is_empty() && !posted.is_empty(); });
    REQUIRE(body.values() == std::vector{Value::from(21.5)});
    REQUIRE(code.values() == std::vector{Value::from(200)});
    REQUIRE(*e.node_status(get) == "HTTP 200");
    REQUIRE(posted.values() == std::vector{Value::list({Value::from(1), Value::from(2)})});
    REQUIRE(paths.values() == std::vector{Value::symbol("/sensor")});
    REQUIRE(methods.values() == std::vector{Value::symbol("POST")});

    // a URL on the inlet changes the target and requests; a refused connection is an error
    e.send(PortRef{get, 0}, Value::symbol("http://127.0.0.1:" + std::to_string(free_port()) + "/"));
    testing::wait_for(e, 5000ms, [&] { return e.node_error(get) != nullptr; });
    REQUIRE(*e.node_status(get) == "error");
}

TEST_CASE("http.request times out", "[net]")
{
    app();
    QTcpServer silent; // accepts, never answers
    REQUIRE(silent.listen(QHostAddress::LocalHost, 0));
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const NodeId get = *e.add_node_text(
        "http.request http://127.0.0.1:" + std::to_string(silent.serverPort()) + "/ @timeout 0.3");
    const auto t0 = std::chrono::steady_clock::now();
    e.send(PortRef{get, 0}, Value::bang());
    testing::wait_for(e, 5000ms, [&] { return e.node_error(get) != nullptr; });
    REQUIRE(e.node_error(get) != nullptr);
    REQUIRE(std::chrono::steady_clock::now() - t0 < 3s);
}

TEST_CASE("ws.client: echo, then reconnection", "[net]")
{
    app();
    const std::uint16_t port = free_port();
    Echo echo(port);
    io::QtIoRuntime rt;
    Engine e(registry(), ClockMode::Real);
    e.set_runtime(&rt);
    const NodeId n = *e.add_node_text("ws.client ws://127.0.0.1:" + std::to_string(port) + "/");
    const auto got = testing::probe(e, n, 0);
    const auto status = testing::probe(e, n, 1);
    // sent before the connection exists: it waits for it
    e.send(PortRef{n, 0}, Value::list({Value::symbol("hello"), Value::from(3)}));
    testing::wait_for(e, 10000ms, [&] { return !got.is_empty(); });
    REQUIRE(got.take() == std::vector{Value::list({Value::symbol("hello"), Value::from(3)})});
    REQUIRE(status.take() == std::vector{Value::symbol("connected")});

    echo.stop();
    testing::wait_for(e, 5000ms, [&] { return !status.is_empty(); });
    REQUIRE(status.take().front() == Value::symbol("disconnected"));
    echo.start();
    testing::wait_for(e, 10000ms, [&] {
        const auto v = status.values();
        return std::ranges::find(v, Value::symbol("connected")) != v.end();
    });
    e.send(PortRef{n, 0}, Value::string("again"));
    testing::wait_for(e, 5000ms, [&] { return !got.is_empty(); });
    REQUIRE(got.values() == std::vector{Value::string("again")}); // not JSON: a string
}
