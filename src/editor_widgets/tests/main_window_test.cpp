// The main window offscreen: the connect screen, menus routed to the editor, the palette, the
// console, the status line, and the return to the connect screen when the connection is lost.
#include <filesystem>
#include <fstream>
#include <string_view>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QShortcut>
#include <QStatusBar>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWidgetAction>
#include <QWindow>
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
        // the read-only role shows in the header of the menu, with the way to take the lock
        QVERIFY(w->menu_header()->role().startsWith("read-only"));
        QCOMPARE(w->menu_header()->action_text(), QString("Take lock"));
        QVERIFY(!w->mode_pill()->run_enabled()); // the run button is the editor's
    }

    void the_palette_searches_and_adds()
    {
        auto w = window();
        PaletteView *pal = w->palette();
        QTRY_VERIFY(pal->visible_types().size() > 10); // every node type
        // groups: the widgets first, as a grid of icons
        QCOMPARE(pal->categories().front(), QString("ui"));
        QVERIFY(!pal->item("slider")->icon().isNull());
        QVERIFY(pal->item("slider")->text().isEmpty());
        QVERIFY(pal->item("slider")->toolTip().contains("Slider"));
        QVERIFY(pal->item("metro")->text().startsWith("metro"));
        QVERIFY(pal->visible_types().indexOf("button") < pal->visible_types().indexOf("slider"));
        pal->search_field()->setText("metro");
        QVERIFY(pal->visible_types().size() >= 1);
        QCOMPARE(pal->visible_types().front(), QString("metro"));
        QTest::keyClick(pal->search_field(), Qt::Key_Return); // the best hit
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].text), QString("metro"));
        // a click adds another one, a step away
        QListWidgetItem *it = pal->item("metro");
        QTest::mouseClick(it->listWidget()->viewport(), Qt::LeftButton, {},
                          it->listWidget()->visualItemRect(it).center());
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{2});
        pal->search_field()->setText("zzzzzz");
        QCOMPARE(pal->visible_types().size(), 0);
    }

    void the_palette_collapses_a_category()
    {
        auto w = window();
        PaletteView *pal = w->palette();
        QTRY_VERIFY(pal->item("metro") != nullptr);
        QVERIFY(pal->item("metro")->listWidget()->isVisibleTo(pal));
        pal->set_collapsed("time", true);
        QVERIFY(!pal->item("metro")->listWidget()->isVisibleTo(pal));
        QVERIFY(pal->collapsed("time"));
    }

    void a_dragged_entry_lands_where_it_is_dropped_and_is_cancelled_outside()
    {
        auto w = window();
        PatchView *v = w->view();
        QTRY_VERIFY(w->palette()->item("slider") != nullptr);
        std::unique_ptr<QMimeData> mime(PaletteView::mime_of("slider"));
        const QPointF at(120, 90);
        QDragEnterEvent enter(at.toPoint(), Qt::CopyAction, mime.get(), Qt::LeftButton, {});
        QApplication::sendEvent(v, &enter);
        QVERIFY(enter.isAccepted());
        QDragMoveEvent move(QPoint(130, 95), Qt::CopyAction, mime.get(), Qt::LeftButton, {});
        QApplication::sendEvent(v, &move);
        QCOMPARE(v->ghost_type(), QString("slider")); // the ghost follows
        QCOMPARE(v->ghost_pos(), QPointF(130, 95));
        // released outside the canvas: leaves, nothing is added
        QDragLeaveEvent leave;
        QApplication::sendEvent(v, &leave);
        QVERIFY(v->ghost_type().isEmpty());
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{0});
        // released on the canvas
        QApplication::sendEvent(v, &enter);
        QDropEvent drop(at, Qt::CopyAction, mime.get(), Qt::LeftButton, {});
        QApplication::sendEvent(v, &drop);
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});
        const auto &n = w->session()->snapshot.nodes[0];
        QCOMPARE(QString::fromStdString(n.text), QString("slider"));
        const Vec2 want = w->editor()->view.to_patch({120, 90});
        QCOMPARE(n.pos[0], std::round(want.x));
        QCOMPARE(n.pos[1], std::round(want.y));
        QVERIFY(v->ghost_type().isEmpty());
    }

    void a_real_drag_starts_from_an_icon_of_the_palette()
    {
        // the drop itself is covered by the synthetic drag events above: the offscreen platform
        // does not carry mouse moves into a running drag
        auto w = window();
        QTRY_VERIFY(w->palette()->item("slider") != nullptr);
        QTest::qWait(100);
        QListWidgetItem *it = w->palette()->item("slider");
        QListWidget *list = it->listWidget();
        QWindow *win = w->windowHandle();
        const QPoint start = list->viewport()->mapTo(w.get(), list->visualItemRect(it).center());
        QStringList began;
        connect(w->palette(), &PaletteView::drag_started, this,
                [&](const QString &t) { began << t; });
        QTimer::singleShot(300, [&] { QTest::mouseRelease(win, Qt::LeftButton, {}, start); });
        QTest::mousePress(win, Qt::LeftButton, {}, start);
        QTest::mouseMove(win, start + QPoint(30, 30)); // past the drag distance
        QTest::qWait(500);
        QCOMPARE(began, QStringList{"slider"});
        // a plain click does not drag
        began.clear();
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(it).center());
        QVERIFY(began.isEmpty());
    }

    void a_viewer_only_looks_at_the_palette()
    {
        auto w = window(protocol::Role::Viewer);
        QTRY_VERIFY(w->palette()->item("metro") != nullptr);
        const auto before = w->session()->snapshot.nodes.size(); // a viewer cannot start anew
        w->palette()->search_field()->setText("metro");
        QTest::keyClick(w->palette()->search_field(), Qt::Key_Return);
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), before);
        std::unique_ptr<QMimeData> mime(PaletteView::mime_of("metro"));
        QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, mime.get(), Qt::LeftButton, {});
        QApplication::sendEvent(w->view(), &enter);
        QVERIFY(w->view()->ghost_type().isEmpty());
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

    void the_inspector_edits_text_sends_values_and_shows_live_outlets()
    {
        auto w = window();
        w->editor()->add_object("+ 1", {0, 0});
        w->poll();
        InspectorView *in = w->inspector();
        QVERIFY(in != nullptr);
        QVERIFY(in->text_edit() != nullptr);
        QCOMPARE(in->text_edit()->text(), QString("+ 1"));
        // retype through the inspector
        in->text_edit()->setText("+ 5");
        QTest::keyClick(in->text_edit(), Qt::Key_Return);
        w->poll();
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].text), QString("+ 5"));
        // send a value to the left inlet; the live value of the outlet follows
        QVERIFY(in->send_field(0) != nullptr);
        in->send_field(0)->setText("10");
        QTest::keyClick(in->send_field(0), Qt::Key_Return);
        w->poll();
        w->poll(); // subscribes to the outlet
        engine.drain_events();
        hub.flush(engine, hub::Hub::Clock::now() + std::chrono::seconds(1));
        w->session()->req(protocol::req::SendValue{PortRef{w->session()->snapshot.nodes[0].id, 0},
                                                   Value::from(std::int64_t{10})});
        hub.flush(engine, hub::Hub::Clock::now() + std::chrono::seconds(2));
        w->poll();
        w->poll();
        QCOMPARE(in->outlet_value(0), QString("15.0")); // arithmetic is f64
        // nothing selected: the document summary
        w->editor()->clear_selection();
        w->poll();
        QVERIFY(in->summary() != nullptr);
        QVERIFY(in->summary()->text().contains("1 nodes"));
    }

    void the_inspector_edits_code_of_a_formula()
    {
        auto w = window();
        w->editor()->add_object("formula y = x * 2", {0, 0});
        w->poll();
        InspectorView *in = w->inspector();
        QVERIFY(in->code_edit() != nullptr);
        QCOMPARE(in->code_edit()->toPlainText(), QString("y = x * 2"));
        in->code_edit()->setPlainText("y = x * 3\nz = y + 1");
        QTest::mouseClick(in->apply_button(), Qt::LeftButton);
        w->poll();
        const auto &n = w->session()->snapshot.nodes[0];
        QCOMPARE(n.ports.outlets.size(), std::size_t{2}); // y and z
    }

    void a_selected_connection_can_be_reordered()
    {
        auto w = window();
        auto &e = *w->editor();
        e.add_object("bang", {0, 0});
        w->poll();
        const NodeId b = *e.selection.begin();
        e.add_object("print a", {0, 100});
        w->poll();
        const NodeId p1 = *e.selection.begin();
        e.add_object("print b", {100, 100});
        w->poll();
        const NodeId p2 = *e.selection.begin();
        e.connect(PortRef{b, 0}, PortRef{p1, 0});
        e.connect(PortRef{b, 0}, PortRef{p2, 0});
        w->poll();
        e.select_connection(PortRef{b, 0}, PortRef{p1, 0});
        w->poll();
        QVERIFY(w->inspector()->later_button() != nullptr);
        QTest::mouseClick(w->inspector()->later_button(), Qt::LeftButton);
        w->poll();
        // p1 now goes second
        std::vector<Connection> from_b;
        for (const auto &c : w->session()->snapshot.connections)
            if (c.from.node == b)
                from_b.push_back(c);
        QCOMPARE(from_b.size(), std::size_t{2});
        const auto first = std::ranges::min_element(from_b, {}, &Connection::order);
        QCOMPARE(first->to.node, p2);
    }

    void the_devices_window_lists_device_nodes()
    {
        auto w = window();
        w->trigger("view.devices");
        QVERIFY(w->devices_window() != nullptr);
        QVERIFY(w->devices_window()->isVisible());
        QVERIFY(w->action("view.devices")->isChecked());
        QVERIFY(!w->devices_window()->empty_text().isEmpty());
        w->trigger("view.devices");
        QVERIFY(!w->devices_window()->isVisible());
    }

    void the_file_dialog_browses_the_engines_files()
    {
        namespace fs = std::filesystem;
        const fs::path root = fs::temp_directory_path();
        const fs::path dir = root / "hy-dialog-test";
        fs::remove_all(dir);
        fs::create_directories(dir / "sub");
        std::ofstream(dir / "a.hyp") << "x";
        std::ofstream(dir / "sub" / "b.hyp") << "x";
        std::ofstream(dir / "notes.txt") << "x";
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{hub::HubConfig{dir, "t", false}, e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        FileDialog dlg(s, false);
        s.poll();
        dlg.refresh();
        QCOMPARE(dlg.list()->count(), 2); // sub/ and a.hyp: directories first, no .txt
        QVERIFY(dlg.list()->item(0)->text().contains("sub"));
        dlg.activate(dlg.list()->item(0)); // into sub
        s.poll();
        dlg.refresh();
        QCOMPARE(dlg.directory(), QString("sub"));
        QCOMPARE(dlg.list()->count(), 2); // .. and b.hyp
        QCOMPARE(dlg.list()->item(0)->text(), QString(".."));
        dlg.activate(dlg.list()->item(1));
        QCOMPARE(dlg.accepted_path(), QString("sub/b.hyp"));
        FileDialog save(s, true);
        save.name_edit()->setText("new");
        save.accept_name();
        QCOMPARE(save.accepted_path(), QString("new"));
        fs::remove_all(dir);
    }

    void every_window_renders()
    {
        auto w = window();
        w->editor()->add_object("metro 100", {0, 0});
        if (!qEnvironmentVariable("HY_SCREENSHOTS").isEmpty()) { // a fuller patch for the pictures
            int x = 0;
            for (const char *k : {"button", "toggle", "number", "slider", "knob", "display", "led",
                                  "gauge", "bar", "radio a b c", "menu a b c", "textedit"})
                w->editor()->add_object(k, {static_cast<float>(x += 70), 60});
            w->editor()->add_object("chart", {70, 200});
            w->editor()->add_object("xy", {400, 200});
            w->editor()->add_object("histogram", {70, 400});
            w->editor()->add_object("table", {330, 400});
        }
        w->poll();
        w->trigger("view.devices");
        const QString dir = qEnvironmentVariable("HY_SCREENSHOTS");
        QTest::qWait(100); // the layouts settle
        // every window in both themes (M12-01); the pictures carry the name of the theme
        for (const char *theme : {"dark", "light"}) {
            const bool light = std::string_view(theme) == "light";
            w->trigger(light ? "view.theme.Light" : "view.theme.Dark");
            QTest::qWait(50);
            const auto check = [&](QWidget *widget, const char *name) {
                const QImage img = widget->grab().toImage();
                QVERIFY2(!img.isNull() && img.width() > 50 && img.height() > 50, name);
                // not blank: more than one colour
                QSet<QRgb> colours;
                for (int y = 0; y < img.height(); y += 2)
                    for (int x = 0; x < img.width(); x += 2)
                        colours.insert(img.pixel(x, y));
                QVERIFY2(colours.size() > 3, name);
                if (!dir.isEmpty())
                    img.save(dir + "/" + name + "-" + theme + ".png");
            };
            if (!dir.isEmpty() && std::string_view(theme) == "dark") { // a log for the pictures
                for (const char *t :
                     {"connected to 127.0.0.1:7477 as editor", "loaded 7 nodes, 7 connections"})
                    w->session()->logs.push_back(client::LogLine{std::nullopt, t, false});
                for (int i = 4; i < 10; ++i)
                    w->session()->logs.push_back(
                        client::LogLine{NodeId{6}, "print cnt " + std::to_string(i), false});
                w->session()->logs.push_back(
                    client::LogLine{NodeId{4}, "scale: lo expects number, got bang", true});
                w->poll();
            }
            check(w.get(), "main");
            check(w->view(), "patch");
            check(w->inspector(), "inspector");
            check(w->devices_window(), "devices");
            Settings fresh_settings;
            fresh_settings.theme = light ? "Light" : "Dark";
            MainWindow fresh(fresh_settings, false);
            fresh.show();
            check(&fresh, "connect");
            if (!dir.isEmpty()) { // the menu, its File submenu, and the LED in its three states
                QTest::mouseClick(w->menu_button(), Qt::LeftButton);
                QTest::qWait(50);
                check(w->main_menu(), "menu");
                for (QAction *a : w->main_menu()->actions())
                    if (a->menu() && a->text() == "File") {
                        w->main_menu()->setActiveAction(a);
                        QTest::qWait(300);
                        check(a->menu(), "menu-file");
                    }
                w->main_menu()->hide();
                const struct
                {
                    const char *name;
                    Link link;
                    const char *role, *action;
                } states[] = {{"editor", Link::Editor, "editor", ""},
                              {"read-only", Link::ReadOnly, "read-only", "Take lock"},
                              {"lost", Link::Lost, "connection lost", "Retry"}};
                QImage sheet(3 * 230, 130, QImage::Format_ARGB32);
                const Look look = w->view()->look();
                sheet.fill(QColor(look.bg.r, look.bg.g, look.bg.b));
                QPainter sp(&sheet);
                int x = 10;
                for (const auto &st : states) {
                    w->menu_button()->set_link(st.link);
                    w->menu_header()->set_state(st.link, "127.0.0.1:7477", st.role, st.action);
                    w->menu_header()->resize(210, w->menu_header()->sizeHint().height());
                    sp.drawImage(x, 10, w->menu_button()->grab().toImage());
                    sp.drawImage(x, 48, w->menu_header()->grab().toImage());
                    x += 230;
                }
                sp.end();
                sheet.save(dir + "/led-states-" + theme + ".png");
            }
        }
    }

    void breadcrumbs_follow_the_open_subpatches_and_lead_back()
    {
        auto w = window();
        QCOMPARE(w->crumbs(), QStringList{"main"});
        w->editor()->add_object("p outer", {0, 0});
        w->poll();
        w->trigger("edit.open_sub");
        w->poll();
        w->editor()->add_object("p inner", {0, 0});
        w->poll();
        w->trigger("edit.open_sub");
        w->poll();
        QCOMPARE(w->crumbs(), (QStringList{"main", "outer", "inner"}));
        // the crumbs over the canvas: main › outer › inner, a button for each level
        auto *bar = w->crumb_bar();
        QVERIFY(bar->isVisible());
        QCOMPARE(bar->findChildren<QToolButton *>("crumb").size(), 3);
        QCOMPARE(bar->findChildren<QToolButton *>("crumb").first()->text(), QString("main"));
        // a click on "outer" leaves only "inner"
        bar->findChildren<QToolButton *>("crumb").at(1)->click();
        w->poll();
        w->poll();
        QCOMPARE(w->session()->snapshot.scope.size(), std::size_t{1});
        QCOMPARE(w->crumbs(), (QStringList{"main", "outer"}));
        bar->findChildren<QToolButton *>("crumb").first()->click(); // "main": out of all
        w->poll();
        w->poll();
        QVERIFY(w->session()->snapshot.scope.empty());
        QVERIFY(!bar->isVisible());
    }

    void scale_and_layout_actions()
    {
        auto w = window();
        w->trigger("view.scale.125");
        QCOMPARE(w->settings().scale, 1.25);
        QVERIFY(w->action("view.scale.125")->isChecked());
        QVERIFY(!w->action("view.scale.100")->isChecked());
        w->trigger("view.scale.100");
        w->trigger("view.reset_layout"); // does not crash, keeps the docks
        QVERIFY(w->inspector() != nullptr);
    }

    void python_code_is_highlighted()
    {
        auto w = window();
        w->editor()->add_object("py", {0, 0});
        w->poll();
        auto *code = w->inspector()->code_edit();
        QVERIFY(code != nullptr);
        code->setPlainText("@node\ndef f(x):  # twice\n    return x * 2.5 + 'a#b'");
        const auto block = [&](int i) { return code->document()->findBlockByNumber(i); };
        const auto has = [&](int blk, int pos, const QColor &want) {
            for (const auto &r : block(blk).layout()->formats())
                if (pos >= r.start && pos < r.start + r.length &&
                    r.format.foreground().color() == want)
                    return true;
            return false;
        };
        const auto colour = [&](int blk, int pos) {
            for (const auto &r : block(blk).layout()->formats())
                if (pos >= r.start && pos < r.start + r.length)
                    return r.format.foreground().color();
            return QColor();
        };
        QVERIFY(colour(1, 0).isValid());         // def: a keyword
        QVERIFY(colour(0, 0).isValid());         // @node: a decorator
        QVERIFY(colour(1, 12).isValid());        // the comment
        QVERIFY(colour(1, 12) == colour(1, 16)); // one colour over the whole comment
        QVERIFY(colour(1, 0) != colour(1, 12));  // keyword and comment differ
        QVERIFY(colour(2, 15).isValid());        // 2.5: a number
        QVERIFY(colour(2, 22) == colour(2, 24)); // the # inside the string is string-coloured
        Q_UNUSED(has);
    }

    void a_widget_has_an_on_panel_property_in_the_inspector()
    {
        auto w = window();
        auto &e = *w->editor();
        e.add_object("slider", {0, 0});
        w->poll();
        const NodeId id = *e.selection.begin();
        w->poll();
        QCheckBox *box = w->inspector()->on_panel_box();
        QVERIFY(box != nullptr);
        QVERIFY(!box->isChecked());
        box->click();
        w->poll();
        w->poll();
        QVERIFY(w->session()->snapshot.node(id)->panel.has_value());
        QVERIFY(w->inspector()->on_panel_box()->isChecked()); // the inspector follows
        w->inspector()->on_panel_box()->click();
        w->poll();
        w->poll();
        QVERIFY(!w->session()->snapshot.node(id)->panel.has_value());
        // a plain object has no such property
        e.add_object("metro 100", {100, 100});
        w->poll();
        w->poll();
        QVERIFY(w->inspector()->on_panel_box() == nullptr);
    }

    void m_b_t_c_create_a_message_a_bang_a_toggle_and_a_note()
    {
        auto w = window();
        // `m`: a box editor with "message " in it, the cursor at the end
        w->trigger("edit.new_message");
        QTRY_VERIFY(w->view()->box_editor() != nullptr);
        QCOMPARE(w->view()->box_editor()->text(), QString("message "));
        QCOMPARE(w->view()->box_editor()->cursorPosition(), 8);
        QTest::keyClicks(w->view()->box_editor(), "hello 42");
        QTest::keyClick(w->view()->box_editor(), Qt::Key_Return);
        w->poll();
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes.back().text),
                 QString("message hello 42"));
        QVERIFY(*w->session()->snapshot.nodes.back().widget == "message");
        // b, t, c: the objects at once
        for (const char *id : {"edit.new_button", "edit.new_toggle", "edit.new_note"})
            w->trigger(id);
        w->poll();
        const auto &nodes = w->session()->snapshot.nodes;
        QCOMPARE(nodes.size(), std::size_t{4});
        QCOMPARE(QString::fromStdString(nodes[1].ty), QString("button"));
        QCOMPARE(QString::fromStdString(nodes[2].ty), QString("toggle"));
        QCOMPARE(QString::fromStdString(nodes[3].ty), QString("note"));
        // i f s d l: the number boxes, a slider, a dial, an LED
        for (const char *id :
             {"edit.new_int", "edit.new_float", "edit.new_slider", "edit.new_dial", "edit.new_led"})
            w->trigger(id);
        w->poll();
        QCOMPARE(nodes.size(), std::size_t{9});
        QCOMPARE(QString::fromStdString(nodes[4].ty), QString("number"));
        QVERIFY(nodes[4].attrs.contains("int")); // an integer box
        QVERIFY(!nodes[5].attrs.contains("int"));
        QCOMPARE(QString::fromStdString(nodes[6].ty), QString("slider"));
        QCOMPARE(QString::fromStdString(nodes[7].ty), QString("knob"));
        QCOMPARE(QString::fromStdString(nodes[8].ty), QString("led"));
    }

    void ctrl_e_locks_and_unlocks_the_panel()
    {
        auto w = window();
        w->trigger("view.panel");
        PanelWindow *pw = w->panel_window();
        QVERIFY(!pw->canvas().arrange);
        pw->toggle_arrange();
        QVERIFY(pw->canvas().arrange);
        QVERIFY(pw->arrange_box()->isChecked());
        pw->toggle_arrange();
        QVERIFY(!pw->canvas().arrange);
        // the shortcut Ctrl+E of the panel window (the offscreen platform does not route keys to
        // inactive windows: fire it as the key would)
        const auto shortcuts = pw->findChildren<QShortcut *>();
        QVERIFY(!shortcuts.isEmpty());
        QCOMPARE(shortcuts.front()->key(), QKeySequence("Ctrl+E"));
        shortcuts.front()->activated();
        QVERIFY(pw->canvas().arrange);
    }

    void the_panel_window_operates_and_arranges_widgets()
    {
        auto w = window();
        auto &e = *w->editor();
        e.add_object("toggle", {0, 0});
        w->poll();
        const NodeId t = *e.selection.begin();
        w->trigger("view.panel");
        PanelWindow *pw = w->panel_window();
        QVERIFY(pw != nullptr);
        QVERIFY(pw->isVisible());
        QVERIFY(pw->arrange_box()->isEnabled());
        // the toggle is not on the panel yet: the list shows it unmarked
        QCOMPARE(pw->widget_list()->count(), 1);
        QVERIFY(!pw->widget_list()->item(0)->text().startsWith(QString::fromUtf8("\u2713")));
        pw->arrange_box()->setChecked(true);
        pw->widget_list()->setCurrentRow(0);
        QTest::mouseClick(pw->toggle_button(), Qt::LeftButton);
        w->poll();
        pw->refresh();
        QVERIFY(w->session()->snapshot.node(t)->panel.has_value());
        QVERIFY(pw->widget_list()->item(0)->text().startsWith(QString::fromUtf8("\u2713")));
        // a new widget is created and put on the panel at once
        pw->kind_box()->setCurrentText("knob");
        QTest::mouseClick(pw->new_button(), Qt::LeftButton);
        w->poll();
        w->poll();
        int on_panel = 0;
        for (const auto &n : w->session()->snapshot.nodes)
            on_panel += n.panel.has_value();
        QCOMPARE(on_panel, 2);
        // leave Arrange and operate the toggle with the mouse
        pw->arrange_box()->setChecked(false);
        hub.flush(engine, hub::Hub::Clock::now() + std::chrono::seconds(1));
        w->poll();
        const auto *n = w->session()->snapshot.node(t);
        const QPoint c(static_cast<int>(panel_margin + n->panel->pos[0] + n->panel->size[0] / 2),
                       static_cast<int>(panel_margin + n->panel->pos[1] + n->panel->size[1] / 2));
        QTest::mouseClick(pw->view(), Qt::LeftButton, {}, c);
        hub.flush(engine, hub::Hub::Clock::now() + std::chrono::seconds(2));
        w->poll();
        QCOMPARE(w->session()->ui_states.at(t), Value::from(true));
        const QImage img = pw->view()->grab().toImage();
        QVERIFY(!img.isNull());
        // present mode: only the panel
        pw->set_present(true);
        QVERIFY(pw->presenting());
        QVERIFY(pw->controls()->isHidden());
        QTest::keyClick(pw, Qt::Key_Escape);
        QVERIFY(!pw->presenting());
        QVERIFY(!pw->controls()->isHidden());
    }

    // ------------------------------------------------------------------ the shell (M12-02)

    void there_is_no_menubar_statusbar_toolbar_or_console_dock()
    {
        auto w = window();
        QVERIFY(w->findChild<QMenuBar *>() == nullptr);
        QVERIFY(w->findChild<QStatusBar *>() == nullptr);
        QVERIFY(w->findChild<QToolBar *>() == nullptr);
        // the palette and the inspector are still docks (they float in M12-03); the console is not
        for (QDockWidget *d : w->findChildren<QDockWidget *>())
            QVERIFY2(d->objectName() == "palette" || d->objectName() == "inspector",
                     qPrintable(d->objectName()));
        // the canvas fills the central widget, the small widgets lie over it
        QCOMPARE(w->centralWidget(), static_cast<QWidget *>(w->shell()));
        QTRY_COMPARE(w->view()->size(), w->shell()->size());
        QCOMPARE(w->menu_button()->parentWidget(), static_cast<QWidget *>(w->shell()));
        QCOMPARE(w->mode_pill()->parentWidget(), static_cast<QWidget *>(w->shell()));
        QCOMPARE(w->log_mark()->parentWidget(), static_cast<QWidget *>(w->shell()));
        QVERIFY(w->menu_button()->isVisible());
        QVERIFY(w->mode_pill()->isVisible());
    }

    void the_menu_button_and_the_switch_sit_where_the_mock_up_has_them()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 400);
        QCOMPARE(w->menu_button()->geometry(), QRect(8, 8, 30, 30));
        QCOMPARE(w->mode_pill()->size(), QSize(156, 30));
        QCOMPARE(w->mode_pill()->y(), 8);
        const int centre = w->mode_pill()->x() + w->mode_pill()->width() / 2;
        QVERIFY(std::abs(centre - w->shell()->width() / 2) <= 1);
        // the log lies in the bottom right corner: 12 px from the right, 10 px from the bottom
        const QRect log = w->log_mark()->geometry();
        QCOMPARE(w->shell()->width() - log.right() - 1, 12);
        QCOMPARE(w->shell()->height() - log.bottom() - 1, 10);
    }

    void the_menu_button_opens_a_menu_with_a_header_and_four_submenus()
    {
        auto w = window();
        QVERIFY(!w->main_menu()->isVisible());
        QTest::mouseClick(w->menu_button(), Qt::LeftButton);
        QVERIFY(w->main_menu()->isVisible());
        // the header, a separator, then File, Edit, View, Help
        QStringList titles;
        bool header = false;
        for (QAction *a : w->main_menu()->actions()) {
            if (qobject_cast<QWidgetAction *>(a))
                header = true;
            else if (a->menu())
                titles << a->text();
        }
        QVERIFY(header);
        QCOMPARE(titles, (QStringList{"File", "Edit", "View", "Help"}));
        // the items of the old menus are all there, with their shortcuts
        QVERIFY(w->action("file.save")->shortcut() == QKeySequence("Ctrl+S"));
        QVERIFY(w->action("view.run_mode")->shortcut() == QKeySequence("Ctrl+E"));
        w->main_menu()->hide();
        QVERIFY(!w->main_menu()->isVisible());
    }

    void the_led_tells_the_connection_by_shape()
    {
        auto w = window();
        // an editor: a filled square
        QCOMPARE(w->menu_button()->link(), Link::Editor);
        QCOMPARE(w->menu_header()->link(), Link::Editor);
        QCOMPARE(w->menu_header()->role(), QString("editor"));
        QCOMPARE(w->menu_header()->address(), QString("loop"));
        QVERIFY(w->menu_header()->action_text().isEmpty());
        // a viewer: an outline, and "Take lock" in the header
        auto v = window(protocol::Role::Viewer);
        QCOMPARE(v->menu_button()->link(), Link::ReadOnly);
        QVERIFY(v->menu_header()->role().startsWith("read-only")); // + who is editing
        QCOMPARE(v->menu_header()->action_text(), QString("Take lock"));
        // no connection: a crossed square, and "Retry" once an attempt has failed
        MainWindow lost(Settings{}, false);
        lost.show();
        QCOMPARE(lost.menu_button()->link(), Link::Lost);
        QCOMPARE(lost.menu_header()->role(), QString("not connected"));
        QVERIFY(lost.menu_header()->action_text().isEmpty());
        lost.connect_to(QStringLiteral("127.0.0.1:1"));
        QCOMPARE(lost.menu_header()->role(), QString("connecting…"));
        QCOMPARE(lost.menu_header()->action_text(), QString("Cancel"));
        QTRY_VERIFY_WITH_TIMEOUT(!lost.connected(), 3000);
        QCOMPARE(lost.menu_button()->link(), Link::Lost);
        QCOMPARE(lost.menu_header()->role(), QString("connection lost"));
        QCOMPARE(lost.menu_header()->action_text(), QString("Retry"));
        QCOMPARE(lost.menu_header()->address(), QString("127.0.0.1:1"));
        // the shapes are drawn differently
        QImage a(9, 9, QImage::Format_ARGB32), b = a, c = a;
        for (QImage *img : {&a, &b, &c})
            img->fill(Qt::black);
        const struct
        {
            QImage *img;
            Link link;
        } shapes[] = {{&a, Link::Editor}, {&b, Link::ReadOnly}, {&c, Link::Lost}};
        for (const auto &sh : shapes) {
            QPainter p(sh.img);
            paint_led(p, QRectF(0, 0, 9, 9), sh.link, Qt::white);
        }
        QVERIFY(a != b && b != c && a != c);
        QCOMPARE(a.pixelColor(4, 4), QColor(Qt::white)); // filled
        QCOMPARE(b.pixelColor(4, 4), QColor(Qt::black)); // hollow
        QVERIFY(c.pixelColor(4, 4).lightness() > 100); // the cross passes the middle (anti-aliased)
        QCOMPARE(c.pixelColor(4, 0), QColor(Qt::white)); // and it has a frame
    }

    void a_viewer_takes_the_lock_from_the_header_of_the_menu()
    {
        auto w = window(protocol::Role::Viewer);
        QVERIFY(!w->session()->can_edit());
        w->menu_header()->action_button()->click();
        w->poll();
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->session()->can_edit()), 2000);
        QCOMPARE(w->menu_button()->link(), Link::Editor);
        QCOMPARE(w->menu_header()->role(), QString("editor"));
        QVERIFY(w->menu_header()->action_text().isEmpty());
        QVERIFY(w->mode_pill()->run_enabled());
    }

    void the_switch_runs_and_opens_the_panel()
    {
        auto w = window();
        auto *pill = w->mode_pill();
        QVERIFY(pill->run_enabled());
        QVERIFY(!pill->run());
        // the triangle is Ctrl+E: it locks the canvas for running, and back
        QTest::mouseClick(pill, Qt::LeftButton, {}, pill->part_rect(ModePill::Part::Run).center());
        QVERIFY(w->editor()->run_mode);
        QVERIFY(pill->run());
        QTest::mouseClick(pill, Qt::LeftButton, {}, pill->part_rect(ModePill::Part::Run).center());
        QVERIFY(!w->editor()->run_mode);
        QVERIFY(!pill->run());
        // "Patch" is where we are; "Panel" opens the panel window (a mode of this window: M12-04)
        QVERIFY(w->panel_window() == nullptr);
        QTest::mouseClick(pill, Qt::LeftButton, {},
                          pill->part_rect(ModePill::Part::Patch).center());
        QVERIFY(w->panel_window() == nullptr);
        QTest::mouseClick(pill, Qt::LeftButton, {},
                          pill->part_rect(ModePill::Part::Panel).center());
        QVERIFY(w->panel_window() != nullptr);
        QVERIFY(w->panel_window()->isVisible());
        // a viewer has no run button
        auto v = window(protocol::Role::Viewer);
        QTest::mouseClick(v->mode_pill(), Qt::LeftButton, {},
                          v->mode_pill()->part_rect(ModePill::Part::Run).center());
        QVERIFY(!v->editor()->run_mode);
    }

    void shortcuts_work_while_the_menu_is_closed()
    {
        // there is no menu bar to carry them now: the actions belong to the window as well
        auto w = window();
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w.get()));
        QVERIFY(!w->main_menu()->isVisible());
        QVERIFY(!w->editor()->run_mode);
        QTest::keyClick(w.get(), Qt::Key_E, Qt::ControlModifier);
        QVERIFY(w->editor()->run_mode);
        QVERIFY(w->mode_pill()->run()); // the run button follows
        QTest::keyClick(w.get(), Qt::Key_E, Qt::ControlModifier);
        QVERIFY(!w->editor()->run_mode);
    }

    void the_connect_screen_shows_only_the_menu_button()
    {
        MainWindow w(Settings{}, false);
        w.show();
        QVERIFY(w.menu_button()->isVisible());
        QVERIFY(!w.mode_pill()->isVisible());
        QVERIFY(!w.log_mark()->isVisible());
        QVERIFY(!w.crumb_bar()->isVisible());
        // File, Help and Quit work without a connection; the editing items are off
        QVERIFY(w.action("file.quit")->isEnabled());
        QVERIFY(w.action("help.about")->isEnabled());
        QVERIFY(!w.action("file.save")->isEnabled());
    }

    void the_log_is_a_watermark_of_the_last_ten_lines()
    {
        auto w = window();
        QVERIFY(w->log_mark()->isVisible());
        QVERIFY(w->log_mark()->lines().empty());
        auto &logs = w->session()->logs;
        for (int i = 0; i < 14; ++i)
            logs.push_back(client::LogLine{NodeId{static_cast<std::uint32_t>(i)},
                                           "line " + std::to_string(i), false});
        logs.push_back(client::LogLine{std::nullopt, "something failed", true});
        w->poll();
        const auto &lines = w->log_mark()->lines();
        QCOMPARE(lines.size(), std::size_t{10}); // the last ten of fifteen
        QCOMPARE(lines.front().text, QString("line 5"));
        QCOMPARE(lines.front().node, QString("#5"));
        QCOMPARE(lines.front().time.size(), 8); // HH:mm:ss
        QCOMPARE(lines.back().text, QString("something failed"));
        QVERIFY(lines.back().node.isEmpty());
        QVERIFY(lines.back().error);
        QVERIFY(!lines.front().error);
        // the full log keeps everything, in a window that is hidden by default
        QVERIFY(w->console()->toPlainText().contains("line 0"));
        QVERIFY(w->log_window() != nullptr);
        QVERIFY(!w->log_window()->isVisible());
        // the mouse goes through the watermark to the canvas
        QVERIFY(w->log_mark()->testAttribute(Qt::WA_TransparentForMouseEvents));
        QTRY_VERIFY(w->log_mark()->width() > 100);
        QWidget *under = w->shell()->childAt(w->log_mark()->geometry().center());
        QVERIFY(under != nullptr);
        QVERIFY(under != w->log_mark());
        // it is painted: text pixels over nothing else (the widget has no background)
        const QImage img = w->log_mark()->grab().toImage();
        int painted = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                painted += img.pixelColor(x, y).alpha() > 0;
        QVERIFY(painted > 200);
    }

    void an_error_line_is_brighter_than_the_others_not_red()
    {
        auto w = window();
        w->session()->logs.push_back(client::LogLine{std::nullopt, "plain words here", false});
        w->session()->logs.push_back(client::LogLine{std::nullopt, "error words here", true});
        w->poll();
        QCOMPARE(w->log_mark()->lines().size(), std::size_t{2});
        // paint each on its own: the brightest pixel of the error row is `error`, of the other
        // row `weak` (both at the opacity of the watermark, on the colour of the canvas)
        const Look look = w->view()->look();
        const QImage img = w->log_mark()->grab().toImage();
        const int row_h = img.height() / 10;
        const auto brightest = [&](int row) {
            int best = 0;
            for (int y = row * row_h; y < (row + 1) * row_h && y < img.height(); ++y)
                for (int x = img.width() * 1 / 2; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    if (c.alpha() > 0)
                        best = std::max(best, c.red());
                }
            return best;
        };
        // the last two rows of the ten are ours
        const int plain = brightest(8), error = brightest(9);
        QVERIFY2(error > plain, qPrintable(QStringLiteral("%1 vs %2").arg(error).arg(plain)));
        // no red: R = G = B on the lines
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.alpha() > 200)
                    QVERIFY(std::abs(c.red() - c.green()) <= 2 &&
                            std::abs(c.green() - c.blue()) <= 2);
            }
        QVERIFY(look.error.r > look.weak.r);
    }

    void view_log_hides_the_watermark_and_view_log_window_shows_the_full_log()
    {
        auto w = window();
        QVERIFY(w->action("view.log")->isChecked());
        w->trigger("view.log");
        QVERIFY(!w->log_mark()->isVisible());
        QVERIFY(!w->action("view.log")->isChecked());
        w->trigger("view.log");
        QVERIFY(w->log_mark()->isVisible());
        QVERIFY(!w->action("view.log_window")->isChecked());
        w->trigger("view.log_window");
        QVERIFY(w->log_window()->isVisible());
        QVERIFY(w->action("view.log_window")->isChecked());
        w->trigger("view.log_window");
        QVERIFY(!w->log_window()->isVisible());
        // "clear" of the full log clears the watermark too
        w->session()->logs.push_back(client::LogLine{std::nullopt, "hello", false});
        w->poll();
        QCOMPARE(w->log_mark()->lines().size(), std::size_t{1});
        w->log_window()->findChild<QPushButton *>()->click();
        QVERIFY(w->log_mark()->lines().empty());
        QVERIFY(w->console()->toPlainText().isEmpty());
    }

    void the_crumbs_hide_with_no_subpatch_and_sit_right_of_the_menu_button()
    {
        auto w = window();
        QVERIFY(!w->crumb_bar()->isVisible());
        w->editor()->add_object("p inner", {0, 0});
        w->poll();
        w->trigger("edit.open_sub");
        w->poll();
        QVERIFY(w->crumb_bar()->isVisible());
        QVERIFY(w->crumb_bar()->x() > w->menu_button()->geometry().right());
        QCOMPARE(w->crumb_bar()->y(), 8);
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
