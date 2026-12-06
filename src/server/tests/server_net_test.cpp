// The session server over a real WebSocket: handshake (version, token, timeout), roles, requests,
// streams, undecodable frames, the client limit (04 §1, §4, §10). The engine runs on its own
// thread, the server and the clients on the Qt thread of the test.
#include <atomic>
#include <filesystem>
#include <thread>

#include <QSignalSpy>
#include <QWebSocket>
#include <QtTest/QtTest>

#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/protocol/codec.hpp"
#include "hy/server/server.hpp"

using namespace hy;
using namespace hy::protocol;

namespace {

/// What a client sees: every message in order, and the close.
class TestClient : public QObject
{
public:
    explicit TestClient(QObject *parent = nullptr)
        : QObject(parent)
    {
        connect(&ws, &QWebSocket::binaryMessageReceived, this, [this](const QByteArray &b) {
            const std::span<const std::uint8_t> bytes(
                reinterpret_cast<const std::uint8_t *>(b.constData()),
                static_cast<std::size_t>(b.size()));
            auto m = decode_server(bytes);
            if (m)
                msgs.push_back(std::move(*m));
            else
                undecodable++;
        });
        connect(&ws, &QWebSocket::disconnected, this, [this] { closed = true; });
    }
    void open(quint16 port)
    {
        ws.open(QUrl(QStringLiteral("ws://127.0.0.1:%1").arg(port)));
        QTRY_VERIFY_WITH_TIMEOUT(ws.state() == QAbstractSocket::ConnectedState, 3000);
    }
    void send(const ClientMsg &m)
    {
        const auto bytes = encode(m);
        ws.sendBinaryMessage(QByteArray(reinterpret_cast<const char *>(bytes.data()),
                                        static_cast<qsizetype>(bytes.size())));
    }
    void hello(Role role = Role::Editor, std::optional<std::string> token = std::nullopt,
               std::uint32_t protocol = protocol_version)
    {
        send(Hello{protocol, "test", std::move(token), role});
    }
    template <class T>
    const T *find(std::size_t from = 0) const
    {
        for (std::size_t i = from; i < msgs.size(); ++i)
            if (const auto *t = std::get_if<T>(&msgs[i]))
                return t;
        return nullptr;
    }
    /// Sends a request and waits for its reply.
    Response req(Request r)
    {
        const ReqId id = ++next_id;
        send(ClientRequest{id, std::move(r)});
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (std::chrono::steady_clock::now() < deadline) {
            for (const ServerMsg &m : msgs)
                if (const auto *rep = std::get_if<Reply>(&m); rep && rep->id == id)
                    return rep->result;
            QTest::qWait(5);
        }
        return res::Error{"timeout"};
    }

    QWebSocket ws;
    std::vector<ServerMsg> msgs;
    int undecodable = 0;
    bool closed = false;
    ReqId next_id = 0;
};

} // namespace

class ServerNetTest : public QObject
{
    Q_OBJECT

    // the engine side
    std::filesystem::path root;
    std::unique_ptr<Engine> engine;
    std::unique_ptr<hub::Hub> hub;
    std::atomic<bool> stop{false};
    std::thread engine_thread;
    std::unique_ptr<server::Server> srv;

    void start(server::ServerConfig cfg = {})
    {
        root = std::filesystem::temp_directory_path() / "hy-server-net-test";
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        stop = false;
        engine = std::make_unique<Engine>(nodes_std::make_registry(), ClockMode::Real);
        hub = std::make_unique<hub::Hub>(hub::HubConfig{root, "test", false}, *engine);
        srv = std::make_unique<server::Server>(*hub, engine->handle(), std::move(cfg));
        QVERIFY2(srv->listen(QHostAddress::LocalHost, 0), "cannot listen");
        engine_thread = std::thread([this] { server::run_engine(*engine, *hub, stop); });
    }
    void finish()
    {
        srv.reset(); // the clients leave the hub first, while the engine thread still listens
        stop = true;
        if (engine_thread.joinable())
            engine_thread.join();
        hub.reset();
        engine.reset();
        std::filesystem::remove_all(root);
    }

private Q_SLOTS:
    void cleanup() { finish(); }

    void welcome_and_roles()
    {
        start();
        TestClient a, b;
        a.open(srv->port());
        a.hello(Role::Editor);
        QTRY_VERIFY_WITH_TIMEOUT(a.find<Welcome>() != nullptr, 3000);
        QCOMPARE(a.find<Welcome>()->role, Role::Editor);
        QCOMPARE(a.find<Welcome>()->engine_version, std::string("test"));
        QVERIFY(!a.find<Welcome>()->node_types.empty());
        b.open(srv->port());
        b.hello(Role::Editor);
        QTRY_VERIFY_WITH_TIMEOUT(b.find<Welcome>() != nullptr, 3000);
        QCOMPARE(b.find<Welcome>()->role, Role::Viewer); // only one editor
        QCOMPARE(srv->client_count(), std::size_t{2});
        // the viewer takes the lock; the old editor is told
        QVERIFY(std::holds_alternative<res::Ok>(b.req(req::TakeLock{})));
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const Lock *last = nullptr;
                for (const auto &m : a.msgs)
                    if (const auto *l = std::get_if<Lock>(&m))
                        last = l;
                return last && last->you == Role::Viewer;
            }(),
            3000);
    }

    void edit_over_the_network()
    {
        start();
        TestClient a, b;
        a.open(srv->port());
        a.hello(Role::Editor);
        b.open(srv->port());
        b.hello(Role::Viewer);
        // the sockets are independent: be sure both have joined before the edit
        QTRY_VERIFY_WITH_TIMEOUT(a.find<Welcome>() != nullptr && b.find<Welcome>() != nullptr,
                                 3000);
        const auto created = a.req(req::CreateNode{"metro 100", {1, 2}});
        QVERIFY(std::holds_alternative<res::Created>(created));
        // both clients get the diff
        QTRY_VERIFY_WITH_TIMEOUT(a.find<Diff>() != nullptr && b.find<Diff>() != nullptr, 3000);
        QCOMPARE(b.find<Diff>()->upserted.size(), std::size_t{1});
        QCOMPARE(b.find<Diff>()->upserted[0].text, std::string("metro 100"));
        // a viewer cannot edit
        const auto denied = b.req(req::CreateNode{"print", {0, 0}});
        QVERIFY(std::holds_alternative<res::Error>(denied));
        QVERIFY(std::get<res::Error>(denied).message.find("read-only") != std::string::npos);
    }

    void values_stream_to_subscribers()
    {
        start();
        TestClient a;
        a.open(srv->port());
        a.hello(Role::Editor);
        const auto m = a.req(req::CreateNode{"metro 10 @autostart", {0, 0}});
        const NodeId metro = std::get<res::Created>(m).node;
        a.send(Subscribe{1, PortRef{metro, 0}, 50.0f});
        QTRY_VERIFY_WITH_TIMEOUT(a.find<Values>() != nullptr, 3000);
        QCOMPARE(a.find<Values>()->items[0].first, SubId{1});
    }

    void trusted_clients_need_no_token()
    {
        const auto nets = server::parse_trusted("loopback, 192.168.1.0/24 10.0.0.5");
        QVERIFY(nets);
        QCOMPARE(nets->size(), std::size_t{4});
        QVERIFY(server::is_trusted(*nets, QHostAddress(QStringLiteral("192.168.1.77"))));
        QVERIFY(server::is_trusted(*nets, QHostAddress(QStringLiteral("::ffff:10.0.0.5"))));
        QVERIFY(server::is_trusted(*nets, QHostAddress(QStringLiteral("127.0.0.2"))));
        QVERIFY(server::is_trusted(*nets, QHostAddress::LocalHostIPv6));
        QVERIFY(!server::is_trusted(*nets, QHostAddress(QStringLiteral("192.168.2.1"))));
        QVERIFY(!server::is_trusted(*nets, QHostAddress(QStringLiteral("10.0.0.6"))));
        QVERIFY(!server::parse_trusted("192.168.1.300"));
        QVERIFY(server::parse_trusted("")->empty());

        server::ServerConfig cfg;
        cfg.token = "secret";
        cfg.trusted = *server::parse_trusted("loopback");
        start(std::move(cfg));
        TestClient c;
        c.open(srv->port()); // from 127.0.0.1
        c.hello(Role::Editor, std::nullopt);
        QTRY_VERIFY_WITH_TIMEOUT(c.find<Welcome>() != nullptr, 3000);
    }

    void untrusted_clients_still_need_it()
    {
        server::ServerConfig cfg;
        cfg.token = "secret";
        cfg.trusted = *server::parse_trusted("192.168.1.0/24");
        start(std::move(cfg));
        TestClient c;
        c.open(srv->port());
        c.hello(Role::Editor, std::nullopt);
        QTRY_VERIFY_WITH_TIMEOUT(c.find<Rejected>() != nullptr, 3000);
        QCOMPARE(c.find<Rejected>()->reason, std::string("invalid token"));
    }

    void version_and_token_are_checked()
    {
        server::ServerConfig cfg;
        cfg.token = "secret";
        start(std::move(cfg));
        {
            TestClient c;
            c.open(srv->port());
            c.hello(Role::Editor, std::nullopt);
            QTRY_VERIFY_WITH_TIMEOUT(c.find<Rejected>() != nullptr, 3000);
            QCOMPARE(c.find<Rejected>()->reason, std::string("invalid token"));
            QTRY_VERIFY_WITH_TIMEOUT(c.closed, 3000);
        }
        {
            TestClient c;
            c.open(srv->port());
            c.hello(Role::Editor, "wrong!");
            QTRY_VERIFY_WITH_TIMEOUT(c.find<Rejected>() != nullptr, 3000);
        }
        {
            TestClient c;
            c.open(srv->port());
            c.hello(Role::Editor, "secret", 4);
            QTRY_VERIFY_WITH_TIMEOUT(c.find<Rejected>() != nullptr, 3000);
            QCOMPARE(c.find<Rejected>()->reason,
                     std::string("protocol version mismatch: engine 5, client 4"));
        }
        {
            TestClient c;
            c.open(srv->port());
            c.hello(Role::Editor, "secret");
            QTRY_VERIFY_WITH_TIMEOUT(c.find<Welcome>() != nullptr, 3000);
        }
    }

    void silent_and_wrong_first_messages_are_closed()
    {
        server::ServerConfig cfg;
        cfg.hello_timeout = std::chrono::milliseconds(200);
        start(std::move(cfg));
        TestClient quiet;
        quiet.open(srv->port());
        QTRY_VERIFY_WITH_TIMEOUT(quiet.closed, 3000); // no Hello in time
        TestClient wrong;
        wrong.open(srv->port());
        wrong.send(Unsubscribe{1}); // anything but a Hello first
        QTRY_VERIFY_WITH_TIMEOUT(wrong.closed, 3000);
        QCOMPARE(srv->client_count(), std::size_t{0});
    }

    void an_undecodable_frame_is_skipped()
    {
        start();
        TestClient a;
        a.open(srv->port());
        a.hello(Role::Editor);
        QTRY_VERIFY_WITH_TIMEOUT(a.find<Welcome>() != nullptr, 3000);
        a.ws.sendBinaryMessage(QByteArray("\xff\xff\xff\xff", 4));
        const auto r = a.req(req::ListFiles{"."}); // the connection is still there
        QVERIFY(std::holds_alternative<res::Files>(r));
        QVERIFY(!a.closed);
    }

    void too_many_clients_are_rejected()
    {
        server::ServerConfig cfg;
        cfg.max_clients = 1;
        start(std::move(cfg));
        TestClient a, b;
        a.open(srv->port());
        a.hello(Role::Editor);
        QTRY_VERIFY_WITH_TIMEOUT(a.find<Welcome>() != nullptr, 3000);
        b.open(srv->port());
        b.hello(Role::Editor);
        QTRY_VERIFY_WITH_TIMEOUT(b.find<Rejected>() != nullptr, 3000);
        QCOMPARE(b.find<Rejected>()->reason, std::string("too many clients"));
    }

    void a_departing_editor_frees_the_lock()
    {
        start();
        TestClient b;
        b.open(srv->port());
        b.hello(Role::Viewer);
        QTRY_VERIFY_WITH_TIMEOUT(b.find<Welcome>() != nullptr, 3000);
        {
            TestClient a;
            a.open(srv->port());
            a.hello(Role::Editor);
            QTRY_VERIFY_WITH_TIMEOUT(a.find<Welcome>() != nullptr, 3000);
            QTRY_COMPARE_WITH_TIMEOUT(srv->client_count(), std::size_t{2}, 3000);
            a.ws.close();
            QTRY_VERIFY_WITH_TIMEOUT(a.closed, 3000);
        }
        QTRY_COMPARE_WITH_TIMEOUT(srv->client_count(), std::size_t{1}, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const Lock *last = nullptr;
                for (const auto &m : b.msgs)
                    if (const auto *l = std::get_if<Lock>(&m))
                        last = l;
                return last && !last->editor;
            }(),
            3000);
    }
};

QTEST_GUILESS_MAIN(ServerNetTest)
#include "server_net_test.moc"
