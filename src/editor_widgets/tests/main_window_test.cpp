// The main window offscreen: the connect screen, menus routed to the editor, the palette, the
// console, the status line, and the return to the connect screen when the connection is lost.
#include <filesystem>

#include <QAction>
#include <QApplication>
#include <QLineEdit>
#include <QtTest/QtTest>

#include "hy/editor_widgets/main_window.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::editor_widgets;
using namespace hy::client::testing;

class MainWindowTest : public QObject
{
    Q_OBJECT

    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
    std::uint64_t next_id = 0;

    std::unique_ptr<MainWindow> window(protocol::Role role = protocol::Role::Editor)
    {
        auto w = std::make_unique<MainWindow>(Settings{}, false);
        w->show();
        w->attach(std::make_unique<LoopbackTransport>(hub, engine, ++next_id, role), "loop");
        w->poll();
        w->session()->req(protocol::req::New{}); // the hub's document is shared by the tests
        w->poll();
        return w;
    }

private Q_SLOTS:
    void starts_on_the_connect_screen_and_reports_a_refused_connection()
    {
        MainWindow w(Settings{}, false);
        w.show();
        QVERIFY(!w.connected());
        QVERIFY(w.action("edit.undo") != nullptr);
        QVERIFY(!w.action("edit.undo")->isEnabled());
        w.connect_to(QStringLiteral("127.0.0.1:1"));
        QVERIFY(w.connected()); // trying
        QTRY_VERIFY_WITH_TIMEOUT(!w.connected(), 3000);
        QVERIFY(!w.connect_error().isEmpty());
    }

    void menus_follow_the_editor_state()
    {
        auto w = window();
        QVERIFY(w->connected());
        QVERIFY(w->session()->welcomed);
        QTRY_VERIFY(w->action("file.save")->isEnabled());
        QVERIFY(!w->action("edit.undo")->isEnabled()); // nothing to undo yet
        w->editor()->add_object("bang", {0, 0});
        w->poll();
        QVERIFY(w->action("edit.undo")->isEnabled());
        QVERIFY(w->action("edit.delete")->isEnabled()); // the new node is selected
        w->trigger("edit.undo");
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{0});
        QVERIFY(w->action("edit.redo")->isEnabled());
        w->trigger("view.run_mode");
        QVERIFY(w->editor()->run_mode);
        QVERIFY(w->action("view.run_mode")->isChecked());
        QVERIFY(!w->action("edit.paste")->isEnabled());
        w->trigger("view.run_mode");
        QVERIFY(!w->editor()->run_mode);
    }

    void a_viewer_sees_the_menus_disabled()
    {
        auto w = window(protocol::Role::Viewer);
        QVERIFY(!w->session()->can_edit());
        QVERIFY(!w->action("file.save")->isEnabled());
        QVERIFY(!w->action("edit.new_object")->isEnabled());
        QVERIFY(w->action("file.quit")->isEnabled());
        QVERIFY(w->findChild<QLabel *>() != nullptr);
    }

    void the_palette_searches_and_adds()
    {
        auto w = window();
        QTRY_VERIFY(w->palette_list()->count() > 10); // every node type
        w->palette_search()->setText("metro");
        QVERIFY(w->palette_list()->count() >= 1);
        QVERIFY(w->palette_list()->item(0)->text().startsWith("metro"));
        QTest::keyClick(w->palette_search(), Qt::Key_Return); // the best hit
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].text), QString("metro"));
        // a click adds another one, a step away
        QTest::mouseClick(w->palette_list()->viewport(), Qt::LeftButton, {},
                          w->palette_list()->visualItemRect(w->palette_list()->item(0)).center());
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{2});
        w->palette_search()->setText("zzzzzz");
        QCOMPARE(w->palette_list()->count(), 0);
    }

    void the_console_shows_logs_and_errors()
    {
        auto w = window();
        w->editor()->add_object("print hello", {0, 0});
        w->poll();
        const NodeId pr = *w->editor()->selection.begin();
        w->session()->req(protocol::req::SendValue{PortRef{pr, 0}, Value::from(std::int64_t{7})});
        w->poll();
        w->poll();
        engine.drain_events();
        hub.on_events(engine.drain_events());
        hub.flush(engine);
        w->poll();
        w->session()->req(protocol::req::Open{"../nope.hyp"}); // an error reply
        w->poll();
        QVERIFY2(w->console()->toPlainText().contains("invalid path"),
                 qPrintable(w->console()->toPlainText()));
    }

    void the_status_line_and_title_show_the_document()
    {
        auto w = window();
        w->editor()->add_object("p inner", {0, 0});
        w->poll();
        QVERIFY(w->windowTitle().contains("untitled"));
        QVERIFY(w->windowTitle().endsWith("*")); // modified
        w->trigger("edit.open_sub");
        w->poll();
        QCOMPARE(w->session()->snapshot.scope.size(), std::size_t{1});
        w->trigger("edit.close_sub");
        w->poll();
        QVERIFY(w->session()->snapshot.scope.empty());
    }

    void losing_the_connection_returns_to_the_connect_screen()
    {
        auto w = window();
        auto *t = new LoopbackTransport(hub, engine, ++next_id, protocol::Role::Viewer);
        w->attach(std::unique_ptr<client::Transport>(t), "loop2");
        w->poll();
        QVERIFY(w->connected());
        t->close("the engine went away");
        w->poll();
        QVERIFY(!w->connected());
        QCOMPARE(w->connect_error(), QString("the engine went away"));
        QVERIFY(w->view() == nullptr);
    }

    void theme_switch_repaints_with_the_other_look()
    {
        auto w = window();
        const Rgba dark = w->view()->look().bg;
        w->trigger("view.theme.Light");
        QVERIFY(w->view()->look().bg.r > dark.r);
        QVERIFY(w->action("view.theme.Light")->isChecked());
        w->trigger("view.theme.Dark");
        QCOMPARE(w->view()->look().bg.r, dark.r);
    }
};

QTEST_MAIN(MainWindowTest)
#include "main_window_test.moc"
