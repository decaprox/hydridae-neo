// `hyd serve` as a process: the C++ client session against the C++ engine daemon, on
// examples/panel.hyp (widgets, edits, undo, a clean shutdown on SIGTERM).
#include <filesystem>

#include <QProcess>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "hy/client_qt/websocket_transport.hpp"

// X-46: the daemons keep their session in a directory of this test, never in the user's
const bool own_state_dir = [] {
    static QTemporaryDir dir;
    qputenv("XDG_STATE_HOME", dir.path().toUtf8());
    return true;
}();

using namespace hy;
using namespace hy::protocol;

namespace {

/// A running `hyd serve`.
struct Daemon
{
    QProcess proc;
    quint16 port = 0;
    QString log;
    QString listen = QStringLiteral("127.0.0.1:0");

    bool start(const QStringList &extra)
    {
        const QString src = QString::fromUtf8(HY_SOURCE_DIR);
        proc.setProcessChannelMode(QProcess::MergedChannels);
        QStringList args{QStringLiteral("serve"),    src + QStringLiteral("/examples/panel.hyp"),
                         QStringLiteral("--root"),   src,
                         QStringLiteral("--listen"), listen};
        args += extra;
        if (!extra.contains(QStringLiteral("--session")))
            args << QStringLiteral("--fresh"); // each test from its own patch (X-46)
        proc.start(QString::fromUtf8(HYD_BIN), args);
        if (!proc.waitForStarted(5000))
            return false;
        for (int i = 0; i < 100 && port == 0; ++i) {
            proc.waitForReadyRead(100);
            log += QString::fromLocal8Bit(proc.readAll());
            static const QRegularExpression re(QStringLiteral("listening on ws://[0-9.]+:(\\d+)"));
            const auto m = re.match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        return port != 0;
    }
    ~Daemon()
    {
        if (proc.state() != QProcess::NotRunning) {
            proc.terminate();
            if (!proc.waitForFinished(3000))
                proc.kill();
        }
    }
};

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

} // namespace

class ServeTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void serves_the_panel_example_and_stops_cleanly()
    {
        Daemon d;
        QVERIFY2(d.start({}), qPrintable(d.log));
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(d.port);
        client_qt::WebSocketTransport t(
            addr, Hello{protocol_version, "serve-test", std::nullopt, Role::Editor});
        client::Session s(t, addr.toStdString());
        QVERIFY(wait(s, [&] { return s.welcomed; }));
        QVERIFY(s.can_edit());
        QVERIFY(s.snapshot.doc.path.has_value());
        QCOMPARE(*s.snapshot.doc.path, std::string("examples/panel.hyp"));
        QVERIFY(s.snapshot.nodes.size() > 3);
        const auto slider = std::ranges::find_if(
            s.snapshot.nodes, [](const NodeView &n) { return n.ty == "slider"; });
        QVERIFY(slider != s.snapshot.nodes.end());
        const NodeId sid = slider->id;

        // operate the widget; the engine's state comes back
        s.widget_input(sid, Value::from(0.75));
        QVERIFY(wait(s, [&] {
            const auto it = s.ui_states.find(sid);
            return it != s.ui_states.end() && it->second == Value::from(0.75);
        }));

        // an edit and its undo
        const std::size_t n = s.snapshot.nodes.size();
        s.request(req::CreateNode{"bang", {5, 5}}, client::Pending{client::Pending::Kind::Select});
        QVERIFY(wait(s, [&] { return s.snapshot.nodes.size() == n + 1; }));
        s.req(req::Undo{});
        QVERIFY(wait(s, [&] { return s.snapshot.nodes.size() == n; }));

        // a clean shutdown on SIGTERM (what Ctrl-C does)
        d.proc.terminate();
        QVERIFY(d.proc.waitForFinished(5000));
        QCOMPARE(d.proc.exitStatus(), QProcess::NormalExit);
        QCOMPARE(d.proc.exitCode(), 0);
    }

    // X-30: what the parameters of the device nodes can be, from the real daemon
    void lists_the_choices_of_device_nodes()
    {
        Daemon d;
        QVERIFY2(d.start({}), qPrintable(d.log));
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(d.port);
        client_qt::WebSocketTransport t(
            addr, Hello{protocol_version, "serve-test", std::nullopt, Role::Viewer});
        client::Session s(t, addr.toStdString());
        QVERIFY(wait(s, [&] { return s.welcomed; }));
        QVERIFY(s.supports_panel_batch());
        for (const char *type : {"midiin", "serial", "camera", "metro"})
            s.ask_choices(type);
        QVERIFY(wait(s, [&] { return s.choices.size() == 4; }));
        const auto params = [&](const char *type) {
            std::vector<std::string> out;
            for (const ParamChoices &pc : s.choices.at(type))
                out.push_back(pc.param);
            return out;
        };
        if (s.doc_for("midiin"))
            QCOMPARE(params("midiin"), (std::vector<std::string>{"0", "@port"}));
        if (s.doc_for("serial"))
            QCOMPARE(params("serial"), (std::vector<std::string>{"0", "1"}));
        if (s.doc_for("camera")) {
            QCOMPARE(params("camera"), (std::vector<std::string>{"@source", "@pattern"}));
            QCOMPARE(s.choices.at("camera")[0].items.front().value, std::string("test"));
        }
        QVERIFY(s.choices.at("metro").empty());
    }

    void a_token_is_required_when_given()
    {
        Daemon d;
        QVERIFY2(d.start({QStringLiteral("--token"), QStringLiteral("s3cret")}), qPrintable(d.log));
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(d.port);
        {
            client_qt::WebSocketTransport t(
                addr, Hello{protocol_version, "x", std::nullopt, Role::Viewer});
            client::Session s(t, "x");
            std::optional<std::string> reason;
            QVERIFY(wait(s, [&] { return reason.has_value(); }, 3000, &reason));
            QCOMPARE(*reason, std::string("invalid token"));
        }
        client_qt::WebSocketTransport t(addr, Hello{protocol_version, "x", "s3cret", Role::Viewer});
        client::Session s(t, "x");
        QVERIFY(wait(s, [&] { return s.welcomed; }));
    }

    void a_restart_resumes_the_session_and_the_client_comes_back()
    {
        // X-46: an engine stopped and started again (the same machine) brings back its document
        // and widget values; the client's session takes a new transport and sees the restart
        QTemporaryDir dir;
        const QString kept = dir.filePath(QStringLiteral("session.json"));
        Daemon d;
        QVERIFY2(d.start({QStringLiteral("--session"), kept}), qPrintable(d.log));
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(d.port);
        const Hello hello{protocol_version, "x", std::nullopt, Role::Editor};
        auto t = std::make_unique<client_qt::WebSocketTransport>(addr, hello);
        client::Session s(*t, "x");
        QVERIFY(wait(s, [&] { return s.welcomed; }));
        const NodeId slider{8};
        s.req(req::WidgetInput{slider, Value::from(77.0)});
        QVERIFY(wait(s, [&] {
            const auto it = s.ui_states.find(slider);
            return it != s.ui_states.end() && it->second.as_f64() == 77.0;
        }));
        // the session file is written within 3 s
        const auto kept_text = [&] {
            QFile f(kept);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        QTRY_VERIFY_WITH_TIMEOUT(kept_text().contains("77"), 6000);
        const std::uint64_t first = s.engine_session;
        d.proc.terminate();
        QVERIFY(d.proc.waitForFinished(5000));
        std::optional<std::string> reason;
        QVERIFY(wait(s, [&] { return reason.has_value(); }, 3000, &reason));
        s.lost();
        QVERIFY(s.reconnecting);
        QVERIFY(!s.can_edit());

        Daemon again;
        again.listen = addr;
        QVERIFY2(again.start({QStringLiteral("--session"), kept}), qPrintable(again.log));
        QVERIFY2(
            again.log.contains("session resumed") ||
                [&] {
                    again.proc.waitForReadyRead(500);
                    again.log += QString::fromLocal8Bit(again.proc.readAll());
                    return again.log.contains("session resumed");
                }(),
            qPrintable(again.log));
        auto t2 = std::make_unique<client_qt::WebSocketTransport>(addr, hello);
        s.reattach(*t2);
        t = std::move(t2);
        QVERIFY(wait(s, [&] { return s.welcomed && !s.reconnecting; }));
        QVERIFY(s.engine_session != first);
        QCOMPARE(s.engine_restarts, 1);
        QVERIFY(s.can_edit()); // the lock was free: taken back
        const auto it = s.ui_states.find(slider);
        QVERIFY(it != s.ui_states.end());
        QCOMPARE(it->second.as_f64(), std::optional<double>(77.0)); // shown again
    }

    void a_dead_engine_is_noticed()
    {
        // a port that takes the connection and never answers: no WebSocket handshake
        QTcpServer mute;
        QVERIFY(mute.listen(QHostAddress::LocalHost));
        client_qt::WebSocketTransport t(QStringLiteral("127.0.0.1:%1").arg(mute.serverPort()),
                                        Hello{protocol_version, "x", std::nullopt, Role::Viewer});
        t.set_timing({300, 100, 500});
        client::Session s(t, "x");
        std::optional<std::string> reason;
        QVERIFY(wait(s, [&] { return reason.has_value(); }, 3000, &reason));
        QCOMPARE(*reason, std::string("no answer from the engine"));
    }

    void bad_arguments_are_errors()
    {
        QProcess p;
        p.start(QString::fromUtf8(HYD_BIN),
                {QStringLiteral("serve"), QStringLiteral("--listen"), QStringLiteral("nonsense")});
        QVERIFY(p.waitForFinished(5000));
        QCOMPARE(p.exitCode(), 2);
        QProcess q;
        q.start(QString::fromUtf8(HYD_BIN), {QStringLiteral("serve"), QStringLiteral("--root"),
                                             QStringLiteral("/nonexistent/dir")});
        QVERIFY(q.waitForFinished(5000));
        QCOMPARE(q.exitCode(), 2);
    }
};

QTEST_GUILESS_MAIN(ServeTest)
#include "serve_test.moc"
