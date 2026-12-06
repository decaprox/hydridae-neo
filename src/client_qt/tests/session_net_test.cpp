// The client Session over a real WebSocket against the C++ server (the same Session, the same
// scenarios as with a loopback), and, if a Rust `hyd` is given in HYD_RUST, against the Rust
// server: the cross-implementation check of stage M4 (04 §11).
#include <atomic>
#include <filesystem>
#include <thread>

#include <QProcess>
#include <QtTest/QtTest>

#include "hy/client_qt/websocket_transport.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/server/server.hpp"

using namespace hy;
using namespace hy::protocol;

class SessionNetTest : public QObject
{
    Q_OBJECT

    std::filesystem::path root;
    std::unique_ptr<Engine> engine;
    std::unique_ptr<hub::Hub> hub;
    std::atomic<bool> stop{false};
    std::thread engine_thread;
    std::unique_ptr<server::Server> srv;

    void start()
    {
        root = std::filesystem::temp_directory_path() / "hy-client-qt-test";
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        stop = false;
        engine = std::make_unique<Engine>(nodes_std::make_registry(), ClockMode::Real);
        hub = std::make_unique<hub::Hub>(hub::HubConfig{root, "test", false}, *engine);
        srv = std::make_unique<server::Server>(*hub, engine->handle(), server::ServerConfig{});
        QVERIFY2(srv->listen(QHostAddress::LocalHost, 0), "cannot listen");
        engine_thread = std::thread([this] { server::run_engine(*engine, *hub, stop); });
    }
    void finish()
    {
        srv.reset();
        stop = true;
        if (engine_thread.joinable())
            engine_thread.join();
        hub.reset();
        engine.reset();
        std::filesystem::remove_all(root);
    }

    /// Polls the session until `pred` holds.
    template <class Pred>
    bool wait(client::Session &s, Pred pred, int ms = 3000,
              std::optional<std::string> *closed = nullptr)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < deadline) {
            if (auto r = s.poll(); r && closed)
                *closed = std::move(r);
            if (pred())
                return true;
            QTest::qWait(5);
        }
        return false;
    }

    /// The scenario of a short editing session, the same for every server.
    void edit_session(const QString &addr, bool expect_editor)
    {
        client_qt::WebSocketTransport t(
            addr, Hello{protocol_version, "cpp-client", std::nullopt, Role::Editor});
        client::Session s(t, addr.toStdString());
        QVERIFY(wait(s, [&] { return s.welcomed; }));
        QCOMPARE(s.can_edit(), expect_editor);
        QVERIFY(!s.node_types.empty());
        QVERIFY(s.doc_for("metro") != nullptr);
        const std::size_t before = s.snapshot.nodes.size();

        s.request(req::CreateNode{"metro 20 @autostart", {10, 10}},
                  client::Pending{client::Pending::Kind::Select});
        QVERIFY(wait(s, [&] { return s.select.has_value(); }));
        const NodeId metro = s.select->front();
        s.select.reset();
        s.request(req::CreateNode{"counter", {10, 80}},
                  client::Pending{client::Pending::Kind::Select});
        QVERIFY(wait(s, [&] { return s.select.has_value(); }));
        const NodeId counter = s.select->front();
        s.req(req::Connect{PortRef{metro, 0}, PortRef{counter, 0}});
        QVERIFY(wait(s, [&] {
            return s.snapshot.nodes.size() == before + 2 && !s.snapshot.connections.empty();
        }));
        QVERIFY(s.snapshot.doc.dirty);

        // live values
        s.want_values({PortRef{counter, 0}});
        QVERIFY(wait(s, [&] { return s.values.contains(PortRef{counter, 0}); }));

        // undo and redo
        s.req(req::Undo{});
        QVERIFY(wait(s, [&] { return s.snapshot.connections.empty(); }));
        s.req(req::Redo{});
        QVERIFY(wait(s, [&] { return !s.snapshot.connections.empty(); }));

        // an error comes back as a log line and a status
        s.req(req::Connect{PortRef{metro, 9}, PortRef{counter, 0}});
        QVERIFY(wait(s, [&] { return s.status.has_value(); }));
        QVERIFY(s.logs.back().error);

        s.req(req::DeleteNodes{{metro, counter}});
        QVERIFY(wait(s, [&] { return s.snapshot.nodes.size() == before; }));
    }

private Q_SLOTS:
    void cleanup() { finish(); }

    void normalizes_addresses()
    {
        QCOMPARE(client_qt::normalize_url("127.0.0.1:7477"), QString("ws://127.0.0.1:7477"));
        QCOMPARE(client_qt::normalize_url("box"), QString("ws://box:7477"));
        QCOMPARE(client_qt::normalize_url(" wss://h/x "), QString("wss://h/x"));
        QCOMPARE(client_qt::normalize_url("ws://h:1"), QString("ws://h:1"));
    }

    void session_over_websocket_against_the_cpp_server()
    {
        start();
        edit_session(QStringLiteral("127.0.0.1:%1").arg(srv->port()), true);
    }

    // X-41: a client for a slow link (chart points only, f32, compressed, 10 rounds a second)
    // ends with the chart a plain client sees
    void a_slow_link_client_sees_the_same_chart()
    {
        start();
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(srv->port());
        client_qt::WebSocketTransport pt(
            addr, Hello{protocol_version, "plain", std::nullopt, Role::Editor});
        client::Session plain(pt, addr.toStdString());
        client_qt::WebSocketTransport st(
            addr, Hello{protocol_version, "slow", std::nullopt, Role::Viewer},
            Options{true, true, true, 10.0f});
        client::Session slow(st, addr.toStdString());
        QVERIFY(wait(plain, [&] { return plain.welcomed; }));
        QVERIFY(wait(slow, [&] { return slow.welcomed; }));
        NodeId ids[3];
        const char *boxes[] = {"metro 1 @autostart", "counter", "chart @span 1000"};
        for (int i = 0; i < 3; ++i) {
            plain.request(req::CreateNode{boxes[i], {10, 60.0f * float(i)}},
                          client::Pending{client::Pending::Kind::Select});
            QVERIFY(wait(plain, [&] { return plain.select.has_value(); }));
            ids[i] = plain.select->front();
            plain.select.reset();
        }
        plain.req(req::Connect{PortRef{ids[0], 0}, PortRef{ids[1], 0}});
        plain.req(req::Connect{PortRef{ids[1], 0}, PortRef{ids[2], 0}});
        // about 1000 points a second: appended frames, and thinned resets worth compressing
        const auto points = [](const client::Session &s, NodeId c) -> std::size_t {
            const auto it = s.ui_states.find(c);
            if (it == s.ui_states.end())
                return 0;
            const auto *l = it->second.get_if<ListPtr>();
            if (!l || (*l)->empty())
                return 0;
            const auto *xy = (**l)[0].get_if<ListPtr>();
            return xy && (*xy)->size() == 2 ? (**xy)[1].get_if<Array>()->size() : 0;
        };
        QVERIFY(wait(slow, [&] { return points(slow, ids[2]) > 500; }, 5000));
        plain.req(req::DeleteNodes{{ids[0]}}); // the chart stops
        const auto last = [&](const client::Session &s) {
            const auto &xy = **(**s.ui_states.at(ids[2]).get_if<ListPtr>())[0].get_if<ListPtr>();
            const Array &y = *xy[1].get_if<Array>();
            return y.get_f64(y.size() - 1).value_or(-1);
        };
        QVERIFY(wait(plain, [&] {
            slow.poll();
            return plain.snapshot.nodes.size() == 2 && points(plain, ids[2]) > 0 &&
                   points(slow, ids[2]) > 0 && last(plain) == last(slow);
        }));
    }

    void a_refused_connection_ends_the_session()
    {
        client_qt::WebSocketTransport t(QStringLiteral("127.0.0.1:1"),
                                        Hello{protocol_version, "x", std::nullopt, Role::Viewer});
        client::Session s(t, "x");
        std::optional<std::string> reason;
        // (QTRY evaluates its expression more than once: remember the reason)
        QVERIFY(wait(s, [&] { return reason.has_value(); }, 3000, &reason));
        QVERIFY(!reason->empty());
        QVERIFY(!s.welcomed);
    }

    void a_rejected_hello_gives_the_reason()
    {
        start();
        client_qt::WebSocketTransport t(QStringLiteral("127.0.0.1:%1").arg(srv->port()),
                                        Hello{3, "old", std::nullopt, Role::Editor});
        client::Session s(t, "x");
        std::optional<std::string> reason;
        QVERIFY(wait(s, [&] { return reason.has_value(); }, 3000, &reason));
        QCOMPARE(*reason, std::string("protocol version mismatch: engine 5, client 3"));
    }

    void session_against_the_rust_server()
    {
        const QByteArray rust = qgetenv("HYD_RUST");
        if (rust.isEmpty() || !QFile::exists(QString::fromLocal8Bit(rust)))
            QSKIP("set HYD_RUST to a Rust `hyd` to run the cross-implementation check");
        const auto dir = std::filesystem::temp_directory_path() / "hy-rust-root";
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.start(QString::fromLocal8Bit(rust),
                {QStringLiteral("serve"), QStringLiteral("--listen"), QStringLiteral("127.0.0.1:0"),
                 QStringLiteral("--root"), QString::fromStdString(dir.string())});
        QVERIFY(p.waitForStarted(5000));
        QString out;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            p.waitForReadyRead(100);
            out += QString::fromLocal8Bit(p.readAll());
            static const QRegularExpression re(QStringLiteral("listening on ws://[0-9.]+:(\\d+)"));
            const auto m = re.match(out);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(out));
        edit_session(QStringLiteral("127.0.0.1:%1").arg(port), true);
        p.terminate();
        p.waitForFinished(3000);
        std::filesystem::remove_all(dir);
    }
};

QTEST_GUILESS_MAIN(SessionNetTest)
#include "session_net_test.moc"
