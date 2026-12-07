// The `hy-editor` binary against the `hyd serve` binary (offscreen).
#include "hy/client_qt/websocket_transport.hpp"
#include "hy/editor_widgets/python_lsp.hpp"
#include <QComboBox>
#include <QLineEdit>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <filesystem>
#include <fstream>
#include <optional>

#include "hy/editor_core/settings.hpp"
#include "hy/editor_widgets/firmware_designer.hpp"
#include "hy/editor_widgets/inspector_view.hpp"
#include "hy/editor_widgets/main_window.hpp"
#include "hy/esp32/config.hpp"
#include <QRegularExpression>
#include <QtTest/QtTest>

class AppTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        // the daemons started here keep their settings apart from the user's (X-35)
        const auto file = std::filesystem::temp_directory_path() / "hy-app-test-hyd.json";
        std::filesystem::remove(file);
        qputenv("HYD_SETTINGS", QByteArray::fromStdString(file.string()));
    }

    // X-35: the engine's settings through a real daemon: read, refused, saved to its file
    void the_engines_settings_are_read_and_saved_by_the_daemon()
    {
        namespace fs = std::filesystem;
        if (QStandardPaths::findExecutable("python3").isEmpty())
            QSKIP("no python3");
        const fs::path venv = fs::temp_directory_path() / "hy-settings-venv";
        fs::remove_all(venv);
        QVERIFY(QProcess::execute("python3", {"-m", "venv", "--without-pip",
                                              QString::fromStdString(venv.string())}) == 0);
        QProcess hyd;
        hyd.setProcessChannelMode(QProcess::MergedChannels);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.remove("VIRTUAL_ENV");
        env.remove("HYDRIDAE_VENV");
        hyd.setProcessEnvironment(env);
        hyd.start(QString::fromUtf8(HYD_BIN), {"serve", "--fresh", "--listen", "127.0.0.1:0"});
        QVERIFY(hyd.waitForStarted(5000));
        QString log;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            hyd.waitForReadyRead(100);
            log += QString::fromLocal8Bit(hyd.readAll());
            const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(log));
        // what it found, said at the start
        QVERIFY2(log.contains("python: ") && log.contains("lsp: ") && log.contains("settings: "),
                 qPrintable(log));
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(port);
        hy::client_qt::WebSocketTransport t(
            addr, hy::protocol::Hello{hy::protocol::protocol_version, "settings-test", std::nullopt,
                                      hy::protocol::Role::Editor});
        hy::client::Session s(t, addr.toStdString());
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.welcomed), 5000);
        s.ask_engine_settings();
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.engine_settings.has_value()), 5000);
        QCOMPARE(QString::fromStdString(s.engine_settings->file),
                 QString::fromLocal8Bit(qgetenv("HYD_SETTINGS")));
        QVERIFY(s.engine_settings->settings.python_venv.empty());
        // library folders: a folder of the engine's machine, used from the next start
        const fs::path libdir = fs::temp_directory_path() / "hy-settings-libs";
        fs::create_directories(libdir);
        s.set_engine_settings({"", 0, "", {"/no/such/folder"}});
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.engine_settings_error.has_value()), 5000);
        QVERIFY(s.engine_settings_error->find("not a folder") != std::string::npos);
        s.engine_settings.reset();
        s.engine_settings_error.reset();
        s.set_engine_settings({"", 0, "", {libdir.string()}});
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.engine_settings.has_value()), 5000);
        QCOMPARE(s.engine_settings->settings.lib_dirs, std::vector<std::string>{libdir.string()});
        QVERIFY(s.engine_settings->restart);
        {
            QProcess libs; // a new hyd reads them
            libs.start(QString::fromUtf8(HYD_BIN), {"libs"});
            QVERIFY(libs.waitForFinished(10000));
            const QString out = QString::fromLocal8Bit(libs.readAll());
            QVERIFY2(out.contains(QString::fromStdString(libdir.string())), qPrintable(out));
        }
        s.engine_settings.reset();
        s.set_engine_settings({"", 0, "", {}});
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.engine_settings.has_value()), 5000);
        fs::remove_all(libdir);
        if (s.engine_settings->python.empty()) { // e.g. Raspberry Pi OS: no Python 3.14
            hyd.terminate();
            hyd.waitForFinished(3000);
            QSKIP("the engine is built without Python: it does not check a venv");
        }
        // not a venv: refused with the reason
        s.set_engine_settings({"/nowhere", 0, "", {}});
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.engine_settings_error.has_value()), 5000);
        QVERIFY(s.engine_settings_error->find("virtual environment") != std::string::npos);
        // a venv: saved, used from the next start
        s.engine_settings.reset();
        s.set_engine_settings({venv.string(), 300, "", {}});
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.engine_settings.has_value()), 5000);
        QCOMPARE(s.engine_settings->settings.python_timeout_ms, 300u);
        if (!s.engine_settings->python.empty())
            QVERIFY(s.engine_settings->restart);
        std::ifstream in(qgetenv("HYD_SETTINGS").toStdString());
        const std::string text((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        QVERIFY2(text.find("hy-settings-venv") != std::string::npos, text.c_str());
        hyd.waitForReadyRead(200);
        log += QString::fromLocal8Bit(hyd.readAll());
        QVERIFY2(log.contains("settings: saved"), qPrintable(log));
        hyd.terminate();
        hyd.waitForFinished(3000);
        fs::remove(qgetenv("HYD_SETTINGS").toStdString());
        fs::remove_all(venv);
    }

    // X-34: completion by a language server on the engine's machine, which sees the engine's venv
    void completion_comes_from_the_engines_machine_and_venv()
    {
        namespace fs = std::filesystem;
        if (QStandardPaths::findExecutable("python3").isEmpty())
            QSKIP("no python3");
        const fs::path venv = fs::temp_directory_path() / "hy-lsp-venv";
        fs::remove_all(venv);
        QVERIFY(QProcess::execute("python3", {"-m", "venv", "--without-pip",
                                              QString::fromStdString(venv.string())}) == 0);
        fs::path sp;
        for (const auto &e : fs::directory_iterator(venv / "lib"))
            sp = e.path() / "site-packages";
        std::ofstream(sp / "hy_remote_probe.py") << "VALUE = 1\n";
        QProcess hyd;
        hyd.setProcessChannelMode(QProcess::MergedChannels);
        hyd.start(QString::fromUtf8(HYD_BIN),
                  {"serve", "--fresh", "--listen", "127.0.0.1:0", "--python-venv",
                   QString::fromStdString(venv.string())});
        QVERIFY(hyd.waitForStarted(5000));
        QString log;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            hyd.waitForReadyRead(100);
            log += QString::fromLocal8Bit(hyd.readAll());
            const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(log));
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(port);
        hy::client_qt::WebSocketTransport t(
            addr, hy::protocol::Hello{hy::protocol::protocol_version, "lsp-test", std::nullopt,
                                      hy::protocol::Role::Editor});
        hy::client::Session s(t, addr.toStdString());
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), s.welcomed), 5000);
        hy::editor_widgets::PythonLsp lsp;
        lsp.set_remote(&s);
        std::optional<QStringList> got;
        lsp.complete("import hy_remote_p", 0, 18,
                     [&](QList<hy::editor_widgets::CompletionItem> items) {
                         QStringList l;
                         for (const auto &c : items)
                             l << c.label;
                         got = l;
                     });
        // no language server on the engine's machine (no jedi): refused, and nothing answers here
        QTRY_VERIFY_WITH_TIMEOUT((s.poll(), lsp.poll(), got.has_value() || s.lsp_refused), 20000);
        if (s.lsp_refused) {
            hyd.terminate();
            hyd.waitForFinished(3000);
            QSKIP("no language server on this machine");
        }
        QVERIFY(lsp.remote());
        QVERIFY2(got->contains("hy_remote_probe"), qPrintable(got->join(' ')));
        hyd.terminate();
        hyd.waitForFinished(3000);
        fs::remove_all(venv);
    }

    // the firmware designer on a real `esp32` node of a real daemon (with steppers and a sensor)
    void the_firmware_designer_opens_on_a_real_esp32_node()
    {
        QProcess hyd;
        hyd.setProcessChannelMode(QProcess::MergedChannels);
        hyd.start(QString::fromUtf8(HYD_BIN), {"serve", "--fresh", "--listen", "127.0.0.1:0"});
        QVERIFY(hyd.waitForStarted(5000));
        QString log;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            hyd.waitForReadyRead(100);
            log += QString::fromLocal8Bit(hyd.readAll());
            const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(log));
        hy::editor_widgets::MainWindow w(hy::editor::Settings{}, false);
        w.resize(1400, 860);
        w.show();
        w.connect_to(QStringLiteral("127.0.0.1:%1").arg(port));
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session() && w.session()->welcomed), 5000);
        if (!w.session()->doc_for("esp32"))
            QSKIP("a build without hy::io_esp32");
        QVERIFY(w.editor()->add_object("esp32", {80, 80}));
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session()->snapshot.nodes.size() == 1), 5000);
        const hy::NodeId id = w.session()->snapshot.nodes[0].id;
        for (int round = 0; round < 2; ++round) {
            w.open_firmware(id);
            QTRY_VERIFY_WITH_TIMEOUT(
                (w.poll(), w.firmware_designer() && w.firmware_designer()->isVisible()), 5000);
            auto *d = w.firmware_designer();
            if (round == 0)
                d->edit([](hy::esp32::Config &c) {
                    hy::esp32::BusConfig st;
                    st.kind = "stepper";
                    st.name = "x";
                    st.step = 25;
                    st.dir = 26;
                    st.en = 27;
                    st.home = 34;
                    st.home_pull = hy::esp32::Pull::None;
                    c.buses.push_back(st);
                    hy::esp32::BusConfig i2c;
                    i2c.devices.push_back({"bmp180", "", -1, 2});
                    c.buses.push_back(i2c);
                });
            for (int i = 0; i < 20; ++i) {
                w.poll();
                QTest::qWait(25);
            }
            QVERIFY(d->apply());
            d->close_back(false);
            QTRY_VERIFY_WITH_TIMEOUT(
                (w.poll(), w.session()->snapshot.node(id)->ports.outlets.size() >= 4), 5000);
        }
        hyd.terminate();
        hyd.waitForFinished(5000);
    }

    // X-46: the engine goes away and comes back; the window waits, read-only, and is the
    // editor again after it, told that the engine restarted
    void the_window_waits_for_the_engine_and_comes_back()
    {
        QTemporaryDir dir;
        const QString kept = dir.filePath("session.json");
        const auto start = [&](QProcess &hyd, const QString &listen) -> quint16 {
            hyd.setProcessChannelMode(QProcess::MergedChannels);
            hyd.start(QString::fromUtf8(HYD_BIN), {"serve", "--listen", listen, "--session", kept});
            if (!hyd.waitForStarted(5000))
                return 0;
            QString log;
            for (int i = 0; i < 100; ++i) {
                hyd.waitForReadyRead(100);
                log += QString::fromLocal8Bit(hyd.readAll());
                const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
                if (m.hasMatch())
                    return static_cast<quint16>(m.captured(1).toUInt());
            }
            return 0;
        };
        QProcess first;
        const quint16 port = start(first, "127.0.0.1:0");
        QVERIFY(port != 0);
        const QString addr = QStringLiteral("127.0.0.1:%1").arg(port);
        hy::editor_widgets::MainWindow w(hy::editor::Settings{}, false);
        w.show();
        w.connect_to(addr);
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session() && w.session()->welcomed), 5000);
        QVERIFY(w.session()->can_edit());
        w.editor()->add_object("metro 100", {40, 40});
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session()->snapshot.nodes.size() == 1), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(QFile(kept).size() > 0, 6000); // kept within 3 s

        first.terminate();
        QVERIFY(first.waitForFinished(5000));
        // still the same window and patch, read-only, trying again
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session() && w.session()->reconnecting), 5000);
        QVERIFY(w.connected());
        QVERIFY(!w.session()->can_edit());
        QCOMPARE(w.session()->snapshot.nodes.size(), std::size_t{1});
        QVERIFY(w.menu_header()->role().startsWith("reconnecting"));
        QCOMPARE(w.menu_header()->action_text(), QString("Disconnect"));
        w.editor()->add_object("print", {80, 80}); // nothing is sent meanwhile
        w.poll();
        QCOMPARE(w.session()->snapshot.nodes.size(), std::size_t{1});

        QProcess second;
        QCOMPARE(start(second, addr), port);
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session()->welcomed && !w.session()->reconnecting),
                                 15000);
        QVERIFY(w.session()->can_edit()); // the lock was free: ours again
        QCOMPARE(w.session()->engine_restarts, 1);
        QCOMPARE(w.session()->snapshot.nodes.size(), std::size_t{1}); // the metro, resumed
        QVERIFY(w.session()->snapshot.doc.dirty);
        QVERIFY(w.menu_header()->role().startsWith("editor"));
        // the log tells the loss and the return
        QStringList log;
        for (const auto &l : w.session()->logs)
            log << QString::fromStdString(l.text);
        const QString all = log.join('\n');
        QVERIFY2(all.contains("connection to " + addr + " lost: ") && all.contains("reconnecting"),
                 qPrintable(all));
        QVERIFY2(all.contains("connected to " + addr + " again after") &&
                     all.contains("the engine restarted"),
                 qPrintable(all));
        second.terminate();
        second.waitForFinished(5000);
    }

    // X-30 through a real daemon: the inspector of `camera` and `serial` offers lists
    void the_inspector_lists_ports_and_cameras_from_the_daemon()
    {
        QProcess hyd;
        hyd.setProcessChannelMode(QProcess::MergedChannels);
        hyd.start(QString::fromUtf8(HYD_BIN), {"serve", "--fresh", "--listen", "127.0.0.1:0"});
        QVERIFY(hyd.waitForStarted(5000));
        QString log;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            hyd.waitForReadyRead(100);
            log += QString::fromLocal8Bit(hyd.readAll());
            const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(log));
        hy::editor_widgets::MainWindow w(hy::editor::Settings{}, false);
        w.show();
        w.connect_to(QStringLiteral("127.0.0.1:%1").arg(port));
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session() && w.session()->welcomed), 5000);
        if (!w.session()->doc_for("camera") || !w.session()->doc_for("serial"))
            QSKIP("a build without hy::cv or hy::io_serial");
        const auto pick = [&](const char *text) {
            w.editor()->add_object(text, {50, 50});
            (void)QTest::qWaitFor(
                [&] {
                    w.poll();
                    return !w.editor()->selection.empty() &&
                           w.session()->snapshot.node(*w.editor()->selection.begin()) &&
                           w.session()->snapshot.node(*w.editor()->selection.begin())->ty == text;
                },
                5000);
        };
        const auto combo_items = [](QLineEdit *f) {
            auto *box = f ? qobject_cast<QComboBox *>(f->parentWidget()) : nullptr;
            QStringList out;
            if (box)
                for (int i = 0; i < box->count(); ++i)
                    out << box->itemText(i);
            return std::pair{box != nullptr, out};
        };
        pick("camera");
        QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.inspector()->refresh(),
                                  combo_items(w.inspector()->attr_field("source")).first),
                                 5000);
        const auto [is_box, cams] = combo_items(w.inspector()->attr_field("source"));
        QVERIFY2(cams.size() >= 2 && cams.front().startsWith("test"), qPrintable(cams.join("|")));
        // a camera moves and goes away like any node
        {
            const hy::NodeId cam = *w.editor()->selection.begin();
            const auto before = w.session()->snapshot.node(cam)->pos;
            w.editor()->move_selection({40, 30});
            QTRY_VERIFY_WITH_TIMEOUT(
                (w.poll(), w.session()->snapshot.node(cam)->pos[0] == before[0] + 40), 5000);
            w.editor()->delete_selection();
            QTRY_VERIFY_WITH_TIMEOUT((w.poll(), w.session()->snapshot.node(cam) == nullptr), 5000);
            for (const auto &l : w.session()->logs)
                qDebug() << QString::fromStdString(l.text);
        }
        pick("serial");
        QTRY_VERIFY_WITH_TIMEOUT(
            (w.poll(), w.inspector()->refresh(), combo_items(w.inspector()->arg_field(0)).first),
            5000);
        hyd.terminate();
        hyd.waitForFinished(3000);
    }

    void the_editor_connects_to_the_daemon_and_is_welcomed()
    {
        QProcess hyd;
        hyd.setProcessChannelMode(QProcess::MergedChannels);
        hyd.start(QString::fromUtf8(HYD_BIN),
                  {"serve", QString::fromUtf8(HY_SOURCE_DIR) + "/examples/panel.hyp", "--root",
                   QString::fromUtf8(HY_SOURCE_DIR), "--listen", "127.0.0.1:0"});
        QVERIFY(hyd.waitForStarted(5000));
        QString log;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            hyd.waitForReadyRead(100);
            log += QString::fromLocal8Bit(hyd.readAll());
            const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(log));

        QProcess ed;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM", "offscreen");
        ed.setProcessEnvironment(env);
        ed.start(QString::fromUtf8(EDITOR_BIN),
                 {QStringLiteral("127.0.0.1:%1").arg(port), "--quit-after-welcome"});
        QVERIFY(ed.waitForFinished(15000));
        QCOMPARE(ed.exitCode(), 0);

        // nothing to connect to: the editor stays on its connect screen and gives up
        QProcess lost;
        lost.setProcessEnvironment(env);
        lost.start(QString::fromUtf8(EDITOR_BIN), {"127.0.0.1:1", "--quit-after-welcome"});
        QVERIFY(lost.waitForFinished(15000));
        QCOMPARE(lost.exitCode(), 3);

        hyd.terminate();
        hyd.waitForFinished(3000);
    }

    void boxes_typed_into_the_canvas_reach_a_real_daemon()
    {
        // the real WebSocket path: replies come later, from the event loop, not at once
        QProcess hyd;
        hyd.setProcessChannelMode(QProcess::MergedChannels);
        hyd.start(QString::fromUtf8(HYD_BIN),
                  {"serve", "--root", QString::fromUtf8(HY_SOURCE_DIR), "--listen", "127.0.0.1:0"});
        QVERIFY(hyd.waitForStarted(5000));
        QString log;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            hyd.waitForReadyRead(100);
            log += QString::fromLocal8Bit(hyd.readAll());
            const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(log));
        hy::editor_widgets::MainWindow w(hy::editor::Settings{}, false);
        w.show();
        w.connect_to(QStringLiteral("127.0.0.1:%1").arg(port));
        QTRY_VERIFY_WITH_TIMEOUT(w.session() && w.session()->welcomed, 5000);
        const auto count = [&] { return w.session()->snapshot.nodes.size(); };
        const std::size_t before = count();
        int y = 40;
        int x = 0; // a new note is 240 x 100: the boxes go to fresh places, not onto it
        for (const char *text : {"metro 100", "note @text \"unterminated", "note @text \"# ok\"",
                                 "nosuchnode 1 2", "note @@@ \\", "slider @min"}) {
            QTest::mouseDClick(w.view(), Qt::LeftButton, {},
                               QPoint(150 + (x += 260) % 780, y += 40));
            QTRY_VERIFY_WITH_TIMEOUT(w.view()->box_editor() != nullptr, 2000);
            QTest::keyClicks(w.view()->box_editor(), text);
            QTest::keyClick(w.view()->box_editor(), Qt::Key_Return);
            QTest::qWait(150); // replies, repaints, timers
        }
        QTRY_VERIFY_WITH_TIMEOUT(count() > before, 3000);
        // File > New, by Ctrl+N and in run mode too: an empty untitled document
        w.trigger(QStringLiteral("view.run_mode"));
        QVERIFY(w.editor()->locked());
        QTest::keyClick(&w, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(count() == 0, 3000);
        QVERIFY(!w.session()->snapshot.doc.path);
        hyd.terminate();
        hyd.waitForFinished(3000);
    }

    void the_editor_is_welcomed_by_the_rust_daemon()
    {
        const QByteArray rust = qgetenv("HYD_RUST");
        if (rust.isEmpty() || !QFile::exists(QString::fromLocal8Bit(rust)))
            QSKIP("set HYD_RUST to a Rust `hyd` to run the cross-implementation check");
        QProcess hyd;
        hyd.setProcessChannelMode(QProcess::MergedChannels);
        hyd.start(QString::fromLocal8Bit(rust),
                  {"serve", QString::fromUtf8(HY_SOURCE_DIR) + "/examples/panel.hyp", "--root",
                   QString::fromUtf8(HY_SOURCE_DIR), "--listen", "127.0.0.1:0"});
        QVERIFY(hyd.waitForStarted(5000));
        QString log;
        quint16 port = 0;
        for (int i = 0; i < 100 && port == 0; ++i) {
            hyd.waitForReadyRead(100);
            log += QString::fromLocal8Bit(hyd.readAll());
            const auto m = QRegularExpression("listening on ws://[0-9.]+:(\\d+)").match(log);
            if (m.hasMatch())
                port = static_cast<quint16>(m.captured(1).toUInt());
        }
        QVERIFY2(port != 0, qPrintable(log));
        QProcess ed;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM", "offscreen");
        ed.setProcessEnvironment(env);
        ed.start(QString::fromUtf8(EDITOR_BIN),
                 {QStringLiteral("127.0.0.1:%1").arg(port), "--quit-after-welcome"});
        QVERIFY(ed.waitForFinished(15000));
        QCOMPARE(ed.exitCode(), 0);
        hyd.terminate();
        hyd.waitForFinished(3000);
    }

    void help_and_version()
    {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM", "offscreen");
        QProcess p;
        p.setProcessEnvironment(env);
        p.start(QString::fromUtf8(EDITOR_BIN), {"--version"});
        QVERIFY(p.waitForFinished(10000));
        QVERIFY(QString::fromLocal8Bit(p.readAllStandardOutput()).contains("0.1.0"));
    }
};

QTEST_MAIN(AppTest)
#include "app_test.moc"

// X-46: the daemons keep their session in a directory of this test, never in the user's
const bool own_state_dir = [] {
    static QTemporaryDir dir;
    qputenv("XDG_STATE_HOME", dir.path().toUtf8());
    return true;
}();
