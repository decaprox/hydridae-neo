// The main window offscreen: the connect screen, menus routed to the editor, the palette, the
// console, the status line, and the return to the connect screen when the connection is lost.
#include <filesystem>
#include <fstream>
#include <string_view>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QScrollBar>
#include <QShortcut>
#include <QStatusBar>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextLayout>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWidgetAction>
#include <QWindow>
#include <QtTest/QtTest>

#include "hy/editor_widgets/code_completer.hpp"
#include "hy/editor_widgets/code_overlay.hpp"
#include "hy/editor_widgets/command_line.hpp"
#include "hy/editor_widgets/file_tools.hpp"
#include "hy/editor_widgets/main_window.hpp"
#include "hy/editor_widgets/node_help.hpp"
#include "hy/editor_widgets/patch_preview.hpp"
#include "hy/editor_widgets/plot_view.hpp"
#include "hy/editor_widgets/presets_popup.hpp"
#include "hy/editor_widgets/python_lsp.hpp"
#include "hy/editor_widgets/reference_window.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"
#include "pen_spy.hpp"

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
        // the screen says where, what happened and what to check
        QCOMPARE(w.connect_error_title(), QString("Could not connect to 127.0.0.1:1"));
        QVERIFY2(w.connect_error_hint().contains("nothing listens"), qPrintable(w.connect_error()));
    }

    void connect_errors_are_explained()
    {
        QVERIFY(explain_connect_error("Connection refused").contains("nothing listens"));
        QVERIFY(explain_connect_error("Host not found").contains("No host"));
        QVERIFY(explain_connect_error("no answer from the engine").contains("No answer"));
        QVERIFY(explain_connect_error("Network unreachable").contains("route"));
        QVERIFY(explain_connect_error("something new").isEmpty());
    }

    void the_connect_screen_lists_recent_hosts_to_connect_again()
    {
        Settings s;
        s.recent = {"pi.local:7477", "10.0.0.5:7477"};
        MainWindow w(s, false);
        w.resize(900, 640);
        w.show();
        QCOMPARE(w.recent_shown(), QStringList({"pi.local:7477", "10.0.0.5:7477"}));
        QList<QPushButton *> rows;
        for (QPushButton *b : w.findChildren<QPushButton *>(QStringLiteral("recent")))
            if (b->isVisibleTo(&w))
                rows << b;
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.front()->text(), QString("pi.local:7477"));
        // a failed attempt from the list: the error over the form, the list stays
        w.connect_recent(QStringLiteral("127.0.0.1:1"));
        QVERIFY(w.connected());
        QTRY_VERIFY_WITH_TIMEOUT(!w.connected(), 3000);
        QCOMPARE(w.connect_error_title(), QString("Could not connect to 127.0.0.1:1"));
        QCOMPARE(w.recent_shown().size(), 2); // only an engine that answered is remembered
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            w.grab().save(dir + "/connect-screen.png");
        w.forget_recent(QStringLiteral("pi.local:7477"));
        QCOMPARE(w.recent_shown(), QStringList({"10.0.0.5:7477"}));
        // an engine that welcomed us goes first
        auto c = window();
        QCOMPARE(c->settings().recent.front(), std::string("loop"));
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
        QVERIFY(!w->action("edit.cut")->isEnabled());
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
        // Esc leaves the search: the query is gone, the canvas has the keyboard
        w->activateWindow();
        pal->search_field()->setFocus();
        QTest::keyClick(pal->search_field(), Qt::Key_Escape);
        QVERIFY(pal->search_field()->text().isEmpty());
        QVERIFY(pal->visible_types().size() > 10);
        QTRY_VERIFY(w->view()->hasFocus());
        // Ctrl+F: back in the search, its text selected
        pal->search_field()->setText("metro");
        QTest::keyClick(pal->search_field(), Qt::Key_Escape);
        QTRY_VERIFY(w->view()->hasFocus());
        pal->search_field()->setText("lin");
        QTest::keyClick(w->view(), Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(pal->search_field()->hasFocus());
        QCOMPARE(pal->search_field()->selectedText(), QString("lin"));
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{2}); // no float box came
    }

    void the_question_mark_shows_the_shortcuts()
    {
        auto w = window();
        w->activateWindow();
        w->view()->setFocus();
        QTRY_VERIFY(w->view()->hasFocus());
        QString title;
        QTimer t;
        t.setInterval(10);
        QObject::connect(&t, &QTimer::timeout, [&] {
            if (QWidget *m = QApplication::activeModalWidget()) {
                title = m->windowTitle();
                m->close();
            }
        });
        t.start();
        QTest::keyClick(w->view(), Qt::Key_Question);
        QTRY_VERIFY(!title.isEmpty());
        QCOMPARE(title, QString("Keyboard shortcuts"));
        // as a US keyboard gives it: Shift+/
        title.clear();
        w->activateWindow();
        w->view()->setFocus();
        QTRY_VERIFY(w->view()->hasFocus());
        QTest::keyClick(w->view(), Qt::Key_Question, Qt::ShiftModifier);
        QTRY_VERIFY(!title.isEmpty());
    }

    void the_palette_collapses_a_category()
    {
        auto w = window();
        PaletteView *pal = w->palette();
        QTRY_VERIFY(pal->item("metro") != nullptr);
        // every group is folded but `ui` until the user opens it
        QVERIFY(pal->collapsed("time"));
        QVERIFY(!pal->item("metro")->listWidget()->isVisibleTo(pal));
        pal->set_collapsed("time", false);
        QVERIFY(pal->item("metro")->listWidget()->isVisibleTo(pal));
        QVERIFY(!pal->collapsed("time"));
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
        w->session()->req(protocol::req::Open{"/no/such/nope.hyp"}); // an error reply
        w->poll();
        QVERIFY2(w->console()->toPlainText().contains("nope.hyp"),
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

    void the_inspector_edits_every_attribute()
    {
        auto w = window();
        w->editor()->add_object("slider @min 2", {0, 0});
        w->poll();
        InspectorView *in = w->inspector();
        const auto node = [&] { return w->session()->snapshot.nodes[0]; };
        // a set attribute and a documented one that is not set
        QVERIFY(in->attr_field("min") != nullptr);
        QCOMPARE(in->attr_field("min")->text(), QString("2"));
        QVERIFY(in->attr_field("max") != nullptr);
        QVERIFY(in->attr_field("max")->text().isEmpty());
        // change one
        in->attr_field("min")->setText("-5");
        QTest::keyClick(in->attr_field("min"), Qt::Key_Return);
        w->poll();
        QCOMPARE(node().attrs.at("min"), Value::from(std::int64_t{-5}));
        // set a documented one
        in->attr_field("max")->setText("10.5");
        QTest::keyClick(in->attr_field("max"), Qt::Key_Return);
        w->poll();
        QCOMPARE(node().attrs.at("max"), Value::from(10.5));
        QVERIFY(QString::fromStdString(node().text).contains("@max 10.5"));
        // add any attribute: a value, and a flag
        in->new_attr_name()->setText("@label");
        in->new_attr_value()->setText("\"gain dB\"");
        QTest::keyClick(in->new_attr_value(), Qt::Key_Return);
        w->poll();
        QCOMPARE(node().attrs.at("label"), Value::string("gain dB"));
        in->new_attr_name()->setText("int");
        QTest::keyClick(in->new_attr_name(), Qt::Key_Return);
        w->poll();
        QCOMPARE(node().attrs.at("int"), Value::from(true));
        QCOMPARE(in->attr_field("label")->text(), QString("\"gain dB\""));
        // emptied: removed
        in->attr_field("min")->clear();
        QTest::keyClick(in->attr_field("min"), Qt::Key_Return);
        w->poll();
        QVERIFY(!node().attrs.contains("min"));
        // a bad name adds nothing
        const auto before = node().attrs.size();
        in->new_attr_name()->setText("1 x");
        QTest::keyClick(in->new_attr_name(), Qt::Key_Return);
        w->poll();
        QCOMPARE(node().attrs.size(), before);
        // in run mode the fields are read-only
        w->editor()->toggle_run_mode();
        w->editor()->select_only(node().id);
        w->poll();
        in->refresh();
        QVERIFY(in->attr_field("max") != nullptr);
        QVERIFY(!in->attr_field("max")->isEnabled());
        QVERIFY(!in->new_attr_name()->isEnabled());
    }

    void the_inspector_edits_arguments_with_choices_enter_applies_esc_puts_back()
    {
        // the ports a type offers (X-30): a stand-in for what midiin gets from RtMidi
        engine.registry().add_choices("metro", "0", [] {
            return std::vector<Choice>{{"250", "a quarter second"}, {"1000", {}}};
        });
        auto w = window();
        w->editor()->add_object("metro 100", {0, 0});
        w->poll();
        w->poll(); // the answer to ListChoices
        InspectorView *in = w->inspector();
        in->refresh();
        const auto node = [&] { return w->session()->snapshot.nodes[0]; };
        QLineEdit *f = in->arg_field(0);
        QVERIFY(f != nullptr);
        QCOMPARE(f->text(), QString("100"));
        // Esc puts back what was there; nothing is sent
        f->setFocus();
        f->setText("500");
        w->activateWindow();
        QTest::keyClick(f, Qt::Key_Escape);
        QCOMPARE(f->text(), QString("100"));
        QTRY_VERIFY(w->view()->hasFocus()); // and the keys are the canvas's again
        w->poll();
        QCOMPARE(QString::fromStdString(node().text), QString("metro 100"));
        // Enter applies: the box is rewritten
        f->setText("500");
        QTest::keyClick(f, Qt::Key_Return);
        w->poll();
        QCOMPARE(QString::fromStdString(node().text), QString("metro 500"));
        // the list offers what the engine found; choosing applies
        in->refresh();
        auto *box = qobject_cast<QComboBox *>(in->arg_field(0)->parentWidget());
        QVERIFY(box != nullptr);
        QCOMPARE(box->count(), 2);
        QCOMPARE(box->itemText(0), QString("a quarter second"));
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            w->inspector_window()->grab().save(dir + QStringLiteral("/inspector-choices.png"));
        box->setCurrentIndex(0);
        Q_EMIT box->activated(0);
        w->poll();
        QCOMPARE(QString::fromStdString(node().text), QString("metro 250"));
        // leaving a field without Enter puts it back too
        in->refresh();
        QLineEdit *g = in->attr_field("autostart");
        QVERIFY(g != nullptr);
        g->setText("1");
        QFocusEvent out(QEvent::FocusOut, Qt::MouseFocusReason);
        QApplication::sendEvent(g, &out);
        QCOMPARE(g->text(), QString());
        w->poll();
        QVERIFY(!node().attrs.contains("autostart"));
        engine.registry().add_choices("metro", "0", [] { return std::vector<Choice>{}; });
    }

    // the language server completes Python: the standard library, the SDK and the names of an
    // inline node (the built-in server on jedi when there is no pylsp)
    void python_code_is_completed_by_a_language_server()
    {
        PythonLsp lsp;
        const auto ask = [&](const QString &code, int line, int col) -> QStringList {
            std::optional<QList<CompletionItem>> got;
            lsp.complete(code, line, col, [&](QList<CompletionItem> items) { got = items; });
            if (!QTest::qWaitFor([&] { return got.has_value(); }, 15000))
                return {QStringLiteral("(no answer)")};
            QStringList labels;
            for (const auto &c : *got)
                labels << c.label;
            return labels;
        };
        const QStringList math = ask(QStringLiteral("import math\nmath.sq"), 1, 7);
        if (!lsp.available())
            QSKIP("no language server (pylsp, jedi-language-server, or python3 with jedi)");
        QVERIFY2(math.contains(QStringLiteral("sqrt")), qPrintable(math.join(' ')));
        const QStringList sdk = ask(QStringLiteral("def fire(x):\n    em"), 1, 6);
        QVERIFY2(sdk.contains(QStringLiteral("emit")), qPrintable(sdk.join(' ')));
        const QStringList node = ask(QStringLiteral("hydridae.No"), 0, 11);
        QVERIFY2(node.contains(QStringLiteral("Node")), qPrintable(node.join(' ')));
        QVERIFY(!lsp.server().isEmpty());
    }

    // typed key by key, as in any editor (owner, 2026-12-04): the list comes with the first
    // letter, narrows as the word grows, closes on a space; the names after a dot come; nothing
    // after `def `; Tab and Enter put in the chosen row
    void typed_completion_follows_the_dot_and_the_prefix()
    {
        PythonLsp lsp;
        QPlainTextEdit edit;
        auto *cc = new CodeCompleter(&edit, &lsp);
        edit.resize(500, 300);
        edit.show();
        edit.activateWindow();
        edit.setFocus();
        if (!QTest::qWaitForWindowActive(&edit))
            QSKIP("no active window here");
        QTest::keyClicks(&edit, "import os.pa");
        if (!QTest::qWaitFor([&] { return cc->open(); }, 15000)) {
            if (!lsp.available())
                QSKIP("no language server");
            QFAIL("no list after `import os.pa`");
        }
        QVERIFY2(cc->shown().contains("path"), qPrintable(cc->shown().join(' ')));
        QTest::keyClick(&edit, Qt::Key_Return); // the chosen row, not a new line
        QCOMPARE(edit.toPlainText(), QString("import os.path"));
        QVERIFY(!cc->open());
        // a new word: the list from its first letters, only what starts with them
        edit.setPlainText("import math\n");
        edit.moveCursor(QTextCursor::End);
        QTest::keyClicks(&edit, "x = ma");
        QTRY_VERIFY_WITH_TIMEOUT(cc->open(), 15000);
        QTest::keyClicks(&edit, "t");
        const auto all_mat = [&] {
            const QStringList l = cc->shown();
            return !l.isEmpty() && std::ranges::all_of(l, [](const QString &w) {
                return w.startsWith("mat", Qt::CaseInsensitive);
            });
        };
        QTRY_VERIFY2(cc->open() && all_mat(), qPrintable(cc->shown().join(' ')));
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            edit.window()->grab().save(dir + QStringLiteral("/completion.png"));
        QVERIFY(cc->shown().contains("math"));
        // Tab: the chosen row
        while (cc->popup()->currentItem()->text() != "math")
            QTest::keyClick(&edit, Qt::Key_Down);
        QTest::keyClick(&edit, Qt::Key_Tab);
        QTRY_VERIFY(edit.toPlainText().endsWith("x = math"));
        QVERIFY(!cc->open());
        // `de` offers, the space after `def` closes, the name after it is not looked up
        edit.setPlainText("import random\n\n");
        edit.moveCursor(QTextCursor::End);
        QTest::keyClicks(&edit, "de");
        QTRY_VERIFY_WITH_TIMEOUT(cc->open(), 15000);
        QTest::keyClicks(&edit, "f ");
        QTRY_VERIFY(!cc->open());
        QTest::keyClicks(&edit, "fire");
        QTest::qWait(500);
        QVERIFY2(!cc->open(), qPrintable(cc->shown().join(' ')));
    }

    // Tab with no list asks: one candidate goes in at once; Down and Enter take another row; no
    // list in a comment or a string; at the start of a line Tab indents
    void tab_completes_with_the_first_candidate_and_enter_with_the_chosen_one()
    {
        PythonLsp lsp;
        QPlainTextEdit edit;
        auto *cc = new CodeCompleter(&edit, &lsp);
        edit.resize(500, 300);
        edit.show();
        edit.activateWindow();
        edit.setFocus();
        if (!QTest::qWaitForWindowActive(&edit))
            QSKIP("no active window here");
        edit.setPlainText("import math\nmath.sq");
        edit.moveCursor(QTextCursor::End);
        QTest::keyClick(&edit, Qt::Key_Tab);
        if (!QTest::qWaitFor([&] { return edit.toPlainText().endsWith("sqrt"); }, 15000)) {
            if (!lsp.available())
                QSKIP("no language server");
            QFAIL(qPrintable(edit.toPlainText()));
        }
        QVERIFY(!cc->open());
        // the list: the second row with the arrow, Enter
        edit.setPlainText("import math\nmath.");
        edit.moveCursor(QTextCursor::End);
        cc->ask();
        QTRY_VERIFY_WITH_TIMEOUT(cc->open(), 15000);
        const QString second = cc->shown().at(1);
        QTest::keyClick(&edit, Qt::Key_Down);
        QTest::keyClick(&edit, Qt::Key_Return);
        QTRY_COMPARE(edit.toPlainText(), QStringLiteral("import math\nmath.") + second);
        // Esc: the list goes, the text stays
        edit.setPlainText("import math\nmath.");
        edit.moveCursor(QTextCursor::End);
        cc->ask();
        QTRY_VERIFY_WITH_TIMEOUT(cc->open(), 15000);
        QTest::keyClick(&edit, Qt::Key_Escape);
        QVERIFY(!cc->open());
        QCOMPARE(edit.toPlainText(), QStringLiteral("import math\nmath."));
        // a name being defined, a comment, a string: no list comes by itself
        for (const char *typed : {"def fire", "class Kal", "x = 1  # a comm", "s = 'ran"}) {
            edit.clear();
            QTest::keyClicks(&edit, typed);
            QTest::qWait(600);
            QVERIFY2(!cc->open(), typed);
        }
    }

    // indentation as in a code editor (owner, 2026-12-04)
    void python_is_indented_as_in_a_code_editor()
    {
        QPlainTextEdit edit;
        new PythonIndent(&edit);
        edit.show();
        edit.setFocus();
        // Enter keeps the indent, one more after a colon
        QTest::keyClicks(&edit, "def f(x):");
        QTest::keyClick(&edit, Qt::Key_Return);
        QTest::keyClicks(&edit, "if x:  # yes");
        QTest::keyClick(&edit, Qt::Key_Return);
        QTest::keyClicks(&edit, "return 1");
        QTest::keyClick(&edit, Qt::Key_Return);
        QCOMPARE(edit.toPlainText(),
                 QString("def f(x):\n    if x:  # yes\n        return 1\n        "));
        // Backspace in the indent: back a level
        QTest::keyClick(&edit, Qt::Key_Backspace);
        QCOMPARE(edit.toPlainText().split('\n').last(), QString("    "));
        // Tab: to the next stop; Shift+Tab: back
        edit.setPlainText("ab");
        edit.moveCursor(QTextCursor::End);
        QTest::keyClick(&edit, Qt::Key_Tab);
        QCOMPARE(edit.toPlainText(), QString("ab  "));
        QTest::keyClick(&edit, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(edit.toPlainText(), QString("ab  ")); // no indent to take back
        // a selection of lines: Tab moves them right, Shift+Tab left, they stay selected
        edit.setPlainText("a = 1\nb = 2\n\nc = 3");
        edit.selectAll();
        QTest::keyClick(&edit, Qt::Key_Tab);
        QCOMPARE(edit.toPlainText(), QString("    a = 1\n    b = 2\n\n    c = 3"));
        QVERIFY(edit.textCursor().hasSelection());
        QTest::keyClick(&edit, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(edit.toPlainText(), QString("a = 1\nb = 2\n\nc = 3"));
        // the line of the cursor moves back with Shift+Tab
        edit.setPlainText("        x");
        edit.moveCursor(QTextCursor::End);
        QTest::keyClick(&edit, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(edit.toPlainText(), QString("    x"));
    }

    void a_double_click_edits_the_code_large_and_a_click_outside_puts_it_back()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("formula y = x * 2", {0, 0});
        w->poll();
        InspectorView *in = w->inspector();
        QVERIFY(in->code_edit() != nullptr);
        QTest::mouseDClick(in->code_edit()->viewport(), Qt::LeftButton, {}, QPoint(10, 8));
        CodeOverlay *o = w->code_overlay();
        QVERIFY(o != nullptr);
        QVERIFY(o->isVisible());
        QVERIFY(o->frame()->width() < w->shell()->width()); // not full screen
        QCOMPARE(o->editor()->toPlainText(), QString("y = x * 2"));
        // typed there, then a click outside the frame: back in the inspector, not applied
        o->editor()->setPlainText("y = x * 3");
        QTest::mouseClick(o, Qt::LeftButton, {}, QPoint(4, 4));
        QVERIFY(!o->isVisible());
        QCOMPARE(in->code_edit()->toPlainText(), QString("y = x * 3"));
        w->poll();
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].text),
                 QString("formula y = x * 2"));
        // Ctrl+Enter applies from there
        QTest::mouseDClick(in->code_edit()->viewport(), Qt::LeftButton, {}, QPoint(10, 8));
        QVERIFY(o->isVisible());
        o->editor()->setPlainText("y = x * 4");
        QTest::keyClick(o->editor(), Qt::Key_Return, Qt::ControlModifier);
        w->poll();
        QVERIFY(QString::fromStdString(w->session()->snapshot.nodes[0].text).contains("x * 4") ||
                w->session()->snapshot.nodes[0].attrs.contains("code"));
        QTest::keyClick(o->editor(), Qt::Key_Escape);
        QVERIFY(!o->isVisible());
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
        fs::copy_file(fs::path(HY_SOURCE_DIR) / "examples" / "hello.hyp", dir / "a.hyp");
        std::ofstream(dir / "sub" / "b.hyp") << "x";
        std::ofstream(dir / "notes.txt") << "some text";
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{hub::HubConfig{dir, "t", false}, e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        FileDialog dlg(s, false);
        dlg.set_look(Look::dark());
        s.poll();
        dlg.refresh();
        QVERIFY(dlg.windowFlags().testFlag(Qt::FramelessWindowHint));
        // the places (X-33): the working folder, home, `/`; the dialog starts in the working
        // folder, by its absolute path
        const QString top = QString::fromStdString(fs::weakly_canonical(dir).string());
        QVERIFY(dlg.system_list()->count() >= 2);
        QCOMPARE(dlg.system_list()->item(0)->data(Qt::UserRole).toString(), top);
        QCOMPARE(dlg.directory(), top);
        QCOMPARE(dlg.path_edit()->text(), top);
        s.poll();
        dlg.refresh();
        // every file, folders first, with times and sizes (X-32)
        QTreeWidget *f = dlg.files();
        QCOMPARE(f->topLevelItemCount(), 3);
        QCOMPARE(f->topLevelItem(0)->text(0), QString("sub"));
        QCOMPARE(f->topLevelItem(1)->text(0), QString("a.hyp"));
        QCOMPARE(f->topLevelItem(2)->text(0), QString("notes.txt"));
        QCOMPARE(f->topLevelItem(2)->text(2), QString("9 B"));
        QVERIFY(!f->topLevelItem(1)->text(1).isEmpty());
        // sorted by size, descending: the folder stays first
        f->sortByColumn(2, Qt::DescendingOrder);
        QCOMPARE(f->topLevelItem(0)->text(0), QString("sub"));
        QCOMPARE(f->topLevelItem(1)->text(0), QString("a.hyp"));
        f->sortByColumn(0, Qt::AscendingOrder);
        // the search
        dlg.search()->setText("note");
        QCOMPARE(f->topLevelItemCount(), 1);
        dlg.search()->clear();
        // the filter: only the patches (and folders)
        dlg.filter()->setCurrentIndex(1);
        QCOMPARE(f->topLevelItemCount(), 2);
        dlg.filter()->setCurrentIndex(0);
        // the first patch is pictured (X-31)
        s.poll();
        dlg.refresh();
        QVERIFY(dlg.preview()->has_patch());
        QVERIFY2(dlg.caption()->text().contains("object"), qPrintable(dlg.caption()->text()));
        if (const QString shots = qEnvironmentVariable("HY_SCREENSHOTS"); !shots.isEmpty()) {
            auto w = window(); // the style of the application, as the editor has it
            dlg.set_look(Look::dark());
            dlg.show();
            QApplication::processEvents();
            dlg.grab().save(shots + QStringLiteral("/open-dialog.png"));
            dlg.hide();
        }
        // a text file is not opened
        dlg.activate(f->topLevelItem(2));
        QVERIFY(dlg.accepted_path().isEmpty());
        // into sub by Enter on its row (the name field holds a.hyp: it is not opened), bookmark
        // it, up, the bookmark leads there again
        QVERIFY(!dlg.name_edit()->text().isEmpty());
        f->setCurrentItem(f->topLevelItem(0));
        QTest::keyClick(f, Qt::Key_Return);
        QVERIFY(dlg.accepted_path().isEmpty());
        QCOMPARE(dlg.result(), int(QDialog::Rejected));
        s.poll();
        dlg.refresh();
        QCOMPARE(dlg.directory(), top + "/sub");
        QCOMPARE(dlg.path_edit()->text(), top + "/sub");
        dlg.add_bookmark();
        QCOMPARE(dlg.bookmarks(), (std::vector<std::string>{(top + "/sub").toStdString()}));
        QCOMPARE(dlg.bookmarks_list()->count(), 1);
        dlg.go_to(top);
        s.poll();
        dlg.refresh();
        QCOMPARE(dlg.directory(), top);
        Q_EMIT dlg.bookmarks_list()->itemClicked(dlg.bookmarks_list()->item(0));
        s.poll();
        dlg.refresh();
        QCOMPARE(dlg.directory(), top + "/sub");
        QCOMPARE(f->topLevelItemCount(), 1);
        dlg.activate(f->topLevelItem(0));
        QCOMPARE(dlg.accepted_path(), top + "/sub/b.hyp");
        // a path typed: anywhere on the machine
        dlg.path_edit()->setText("/");
        Q_EMIT dlg.path_edit()->returnPressed();
        s.poll();
        dlg.refresh();
        QCOMPARE(dlg.directory(), QString("/"));
        QVERIFY(f->topLevelItemCount() > 0);
        // a dialog opens where it was told (the folder of the last patch)
        FileDialog again(s, false);
        again.start_in(top + "/sub");
        s.poll();
        again.refresh();
        QCOMPARE(again.directory(), top + "/sub");
        FileDialog save(s, true);
        s.poll();
        save.refresh();
        save.name_edit()->setText("new");
        save.accept_name();
        s.poll();
        save.refresh();
        QCOMPARE(save.accepted_path(), top + "/new.hyp"); // in the working folder, `.hyp` added
        fs::remove_all(dir);
    }

    void every_window_renders()
    {
        auto w = window();
        w->editor()->add_object("metro 100", {0, 0});
        if (!qEnvironmentVariable("HY_SCREENSHOTS").isEmpty()) { // a fuller patch for the pictures
            int x = 0;
            w->editor()->add_object("py", {600, 60});
            for (const char *k :
                 {"button", "toggle", "valve", "number", "slider", "knob", "display", "led",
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
            if (!dir.isEmpty()) { // the windows of M12-03 by themselves: D3, D4, D5 of the mock-up
                for (const auto &n : w->session()->snapshot.nodes)
                    if (n.ty == "knob")
                        w->editor()->selection = {n.id};
                w->poll();
                QTest::qWait(100);
                w->palette()->search_field()->setText("");
                QTest::qWait(50);
                check(w->palette_window(), "palette");
                check(w->inspector_window(), "inspector-window");
                w->palette()->search_field()->setText("sc");
                QTest::qWait(100);
                check(w->palette_window(), "palette-search");
                w->palette()->search_field()->setText("");
                QTest::qWait(50);
            }
            if (!dir.isEmpty()) { // the panel mode, arranged: N2 / O2 of the mock-up
                float x = 30;
                for (const auto &n : w->session()->snapshot.nodes)
                    if (n.ty == "knob" || n.ty == "chart" || n.ty == "led" || n.ty == "slider") {
                        const bool big = n.ty == "chart";
                        w->session()->req(protocol::req::SetPanel{
                            n.id, PanelPlacement{{x, big ? 130.0f : 30.0f},
                                                 big ? std::array<float, 2>{420, 200}
                                                     : std::array<float, 2>{
                                                           n.ty == "slider" ? 140.0f : 70.0f,
                                                           n.ty == "slider" ? 22.0f : 70.0f}}});
                        x += big ? 0 : 90;
                    }
                w->poll();
                w->poll();
                w->set_mode(ModePill::Mode::Panel);
                if (!w->panel_canvas()->arrange)
                    w->trigger("view.run_mode");
                for (const auto &n : w->session()->snapshot.nodes)
                    if (n.ty == "knob")
                        w->panel_canvas()->selected = n.id;
                w->poll();
                QTest::qWait(150);
                check(w.get(), "panel-mode");
                // the four states of a note on the panel: N3 of the mock-up
                w->panel_view()->grab();
                QTest::mouseDClick(w->panel_view(), Qt::LeftButton, {},
                                   QPoint(w->panel_view()->width() / 2 - 80, 150));
                for (int i = 0; i < 40 && !w->panel_view()->note_editor(); ++i) {
                    w->poll();
                    QTest::qWait(20);
                }
                if (w->panel_view()->note_editor()) {
                    QTest::qWait(100);
                    check(w.get(), "note-1-create");
                    w->panel_view()->note_bar()->size_chosen(2);
                    QTest::keyClicks(w->panel_view()->note_editor(), "Metronome and noise");
                    QTest::qWait(100);
                    check(w.get(), "note-2-edit");
                    QTest::keyClick(w->panel_view()->note_editor(), Qt::Key_Escape);
                    for (int i = 0; i < 6; ++i)
                        w->poll();
                    QTest::qWait(100);
                    check(w.get(), "note-3-selected");
                    w->trigger("view.run_mode"); // lock
                    w->set_present(true);
                    QTest::qWait(100);
                    check(w.get(), "note-4-present");
                    w->set_present(false);
                }
                w->set_mode(ModePill::Mode::Patch);
                w->poll();
                QTest::qWait(50);
            }
            if (!dir.isEmpty()) { // alignment, N5 / O4 of the mock-up: a group, a drag with guides
                w->editor()->add_object("counter 0 16", {20, 500});
                w->poll();
                const NodeId na = *w->editor()->selection.begin();
                w->editor()->add_object("random 0 1", {200, 510});
                w->poll();
                const NodeId nb = *w->editor()->selection.begin();
                w->editor()->add_object("scale 0 15 200 800", {20, 580});
                w->poll();
                const NodeId nc = *w->editor()->selection.begin();
                w->editor()->selection = {na, nb};
                w->poll();
                QTest::qWait(100);
                check(w.get(), "align-group");
                // dragging the third under the first two: its left edge is 3 off the left edge of
                // the first
                w->editor()->selection = {nc};
                w->poll();
                const Rect rc = node_rect(*w->session()->snapshot.node(nc), w->editor()->view);
                const QPoint from(static_cast<int>(rc.x + rc.w / 2),
                                  static_cast<int>(rc.y + rc.h / 2));
                QTest::mousePress(w->view(), Qt::LeftButton, {}, from);
                QTest::mouseMove(w->view(), from + QPoint(-1, -30));
                QTest::mouseMove(w->view(), from + QPoint(-1, -40));
                QTest::qWait(100);
                check(w.get(), "align-drag");
                QTest::mouseRelease(w->view(), Qt::LeftButton, {}, from + QPoint(-1, -40));
                w->poll();
                w->editor()->clear_selection();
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

    // a double click on `p`: the subpatch in a frame over its parent, the palette and the inspector
    // over both; a click outside the frame goes back
    // the grid of `ui` icons is as tall as its rows: the last row is not under the next header
    void the_palette_grid_shows_its_last_row()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->poll();
        QApplication::processEvents();
        PaletteView *pal = w->palette();
        QListWidgetItem *any = pal->item(QStringLiteral("button"));
        QVERIFY(any != nullptr);
        QListWidget *grid = any->listWidget();
        QVERIFY(grid->count() > 4);
        const QRect last = grid->visualItemRect(grid->item(grid->count() - 1));
        QVERIFY(grid->viewport()->rect().contains(last));
        QWidget *next = pal->header(QStringLiteral("flow"));
        QVERIFY(next != nullptr);
        QVERIFY(next->mapTo(pal, QPoint(0, 0)).y() >=
                grid->mapTo(pal, QPoint(0, last.bottom())).y());
    }

    // a node whose parameters have lists (camera, serial): the inspector must not show the hidden
    // popups of its combo boxes, which would take the mouse and the keys from the canvas
    void a_node_with_lists_in_the_inspector_leaves_the_canvas_its_mouse_and_keys()
    {
        engine.registry().add_choices("print", "0",
                                      [] { return std::vector<Choice>{{"one", {}}, {"two", {}}}; });
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        auto &e = *w->editor();
        e.add_object("print hello", {300, 200});
        for (int i = 0; i < 4; ++i)
            w->poll(); // the lists arrive, the inspector is built again
        const NodeId pr = *e.selection.begin();
        QVERIFY(qobject_cast<QComboBox *>(w->inspector()->arg_field(0)->parentWidget()));
        QVERIFY(QApplication::activePopupWidget() == nullptr);
        for (QWidget *top : QApplication::topLevelWidgets())
            QVERIFY2(!(top->isVisible() && top->windowFlags().testFlag(Qt::Popup)),
                     top->metaObject()->className());
        // the node is dragged and deleted with the mouse and the keys
        const Rect r = node_rect(*w->session()->snapshot.node(pr), e.view);
        const QPoint a(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mousePress(w->view(), Qt::LeftButton, {}, a);
        QMouseEvent mv(QEvent::MouseMove, QPointF(a + QPoint(80, 30)),
                       w->view()->mapToGlobal(QPointF(a + QPoint(80, 30))), Qt::NoButton,
                       Qt::LeftButton, {});
        QApplication::sendEvent(w->view(), &mv);
        QTest::mouseRelease(w->view(), Qt::LeftButton, {}, a + QPoint(80, 30));
        w->poll();
        QCOMPARE(w->session()->snapshot.node(pr)->pos[0], 380.0f);
        w->view()->setFocus();
        QTest::keyClick(w->view(), Qt::Key_Delete);
        w->poll();
        QVERIFY(w->session()->snapshot.node(pr) == nullptr);
        engine.registry().add_choices("print", "0", [] { return std::vector<Choice>{}; });
    }

    void a_subpatch_opens_in_a_frame_over_its_parent()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("p inner", {300, 200});
        w->poll();
        const auto &n = w->session()->snapshot.nodes[0];
        const Rect r = node_rect(n, w->editor()->view);
        const QPoint at(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        w->view()->setFocus();
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, at); // the middle button opens it
        for (int i = 0; i < 3; ++i)
            w->poll();
        QCOMPARE(w->session()->snapshot.scope.size(), std::size_t{1});
        QVERIFY(w->shell()->inset());
        const QRect frame(w->view()->mapTo(w->shell(), QPoint(0, 0)), w->view()->size());
        QVERIFY(frame.width() < w->shell()->width() && frame.height() < w->shell()->height());
        QVERIFY(frame.x() > 0 && frame.y() > 0);
        // the floating windows stay over it and work: the palette adds into the subpatch
        QVERIFY(w->palette_window()->isVisible());
        QVERIFY(w->inspector_window()->isVisible() || w->inspector_window()->shown());
        w->editor()->add_object("print inside", {10, 10});
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].ty), QString("print"));
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            w->grab().save(dir + QStringLiteral("/subpatch-inset.png"));
        // a click outside the frame (not on a floating window): back to the parent, whole
        const QPoint outside(frame.center().x(), frame.bottom() + 6);
        QVERIFY(outside.y() < w->shell()->height());
        QTest::mouseClick(w->shell(), Qt::LeftButton, {}, outside);
        for (int i = 0; i < 3; ++i)
            w->poll();
        QVERIFY(w->session()->snapshot.scope.empty());
        QVERIFY(!w->shell()->inset());
        QCOMPARE(w->view()->size(), w->shell()->size());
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

    void a_py_box_is_an_ordinary_box_and_the_middle_button_opens_its_code()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("py noise", {40, 40});
        w->poll();
        const protocol::NodeView &n = w->session()->snapshot.nodes[0];
        QCOMPARE(QString::fromStdString(n.text), QStringLiteral("py noise"));
        const editor::Rect r = node_rect(n, w->editor()->view);
        QCOMPARE(r.h, node_h * w->editor()->view.zoom); // a box of text, as every other
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        // a double click edits its text, as on every box (owner, 2026-12-04)
        QTest::mouseDClick(w->view(), Qt::LeftButton, {}, mid);
        QVERIFY(w->view()->findChild<QLineEdit *>(QStringLiteral("boxeditor")) != nullptr);
        QVERIFY(!w->code_overlay() || !w->code_overlay()->isVisible());
        QTest::keyClick(w->view()->findChild<QLineEdit *>(QStringLiteral("boxeditor")),
                        Qt::Key_Escape);
        // the middle button opens the code; a drag with it only pans
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->code_overlay() != nullptr && w->code_overlay()->isVisible());
        QVERIFY(w->code_overlay()->doc_view() != nullptr); // the docstring column
        // Esc applies what was typed and closes (owner, 2026-12-04)
        w->code_overlay()->editor()->setPlainText("def fire(x):\n    return x + 1");
        QTest::keyClick(w->code_overlay()->editor(), Qt::Key_Escape);
        QVERIFY(!w->code_overlay()->isVisible());
        w->poll();
        const auto code = w->session()->snapshot.nodes[0].attrs.find("code");
        QVERIFY(code != w->session()->snapshot.nodes[0].attrs.end());
        QVERIFY(to_string(code->second).find("x + 1") != std::string::npos);
        // on a keyword the column explains Python in Hydridae
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->code_overlay()->isVisible());
        w->code_overlay()->editor()->setPlainText("def fire(x):\n    return x");
        w->code_overlay()->editor()->moveCursor(QTextCursor::Start);
        w->code_overlay()->ask_doc();
        QVERIFY(w->code_overlay()->doc_view()->toPlainText().contains("Python in Hydridae"));
        // the guide fits its column in the usual window, without scrolling (owner, 2026-12-04)
        w->resize(1100, 700);
        QApplication::processEvents();
        QTest::qWait(50);
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            w->grab().save(dir + QStringLiteral("/code-guide.png"));
        // the overview fits; the reference of the functions comes below it
        QVERIFY(w->code_overlay()->doc_view()->toPlainText().contains("schedule(ms, token=0)"));
        const QTextDocument *doc = w->code_overlay()->doc_view()->document();
        const QTextCursor ref = doc->find(QStringLiteral("Functions"));
        QVERIFY(!ref.isNull());
        QTextBrowser *view = w->code_overlay()->doc_view();
        QVERIFY(view->cursorRect(ref).top() > view->viewport()->height() * 0.7);
        QTest::keyClick(w->code_overlay()->editor(), Qt::Key_Escape);
    }

    void a_middle_click_on_a_subpatch_opens_it()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("p inner", {60, 60});
        w->poll();
        const protocol::NodeView &n = w->session()->snapshot.nodes[0];
        const editor::Rect r = node_rect(n, w->editor()->view);
        QTest::mouseClick(w->view(), Qt::MiddleButton, {},
                          QPoint(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2)));
        w->poll();
        QTRY_VERIFY(w->crumbs().size() == 2); // main › inner
        w->editor()->close_subpatch();
        w->poll();
    }

    void the_language_server_says_the_docstring_under_the_cursor()
    {
        PythonLsp lsp;
        std::optional<QString> got;
        lsp.hover(QStringLiteral("def area(r):\n    \"\"\"Area of a circle.\"\"\"\n    return r\n"
                                 "area(1)\n"),
                  3, 1, [&](QString t) { got = t; });
        if (!QTest::qWaitFor([&] { return got.has_value(); }, 15000) || !lsp.available())
            QSKIP("no language server");
        QVERIFY2(got->contains(QStringLiteral("Area of a circle")), qPrintable(*got));
    }

    void a_double_click_on_a_plot_in_run_mode_opens_it_large()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("chart", {60, 60});
        w->poll();
        w->trigger("view.run_mode");
        const protocol::NodeView &n = w->session()->snapshot.nodes[0];
        const editor::Rect r = node_rect(n, w->editor()->view);
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mouseDClick(w->view(), Qt::LeftButton, {}, mid);
        QWidget *big = plot_window_of(w.get());
        QVERIFY(big != nullptr);
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            QTest::qWait(60);
            w->grab().save(dir + QStringLiteral("/plot-window.png"));
        }
        QCOMPARE(big->geometry(), w->rect()); // over all of the window
        QTest::keyClick(big, Qt::Key_Escape);
        QTRY_VERIFY(plot_window_of(w.get()) == nullptr);
        w->trigger("view.run_mode");
    }

    void a_plot_zooms_about_the_pointer_and_pans_with_the_drag()
    {
        const PlotFrame f{QRectF(0, 0, 100, 100), PlotRange{0, 10, 0, 10}};
        const PlotRange in = zoomed(f, QPointF(50, 50), 1, true, true); // about the middle
        QVERIFY(std::fabs(in.x0 - 1) < 1e-9 && std::fabs(in.x1 - 9) < 1e-9);
        QVERIFY(std::fabs(in.y0 - 1) < 1e-9 && std::fabs(in.y1 - 9) < 1e-9);
        const PlotRange xonly = zoomed(f, QPointF(0, 50), 1, true, false); // about the left edge
        QVERIFY(std::fabs(xonly.x0) < 1e-9 && std::fabs(xonly.x1 - 8) < 1e-9);
        QCOMPARE(xonly.y1, 10.0);
        // dragged right by a tenth: the data moves right, the range left; up: the range down
        const PlotRange p = panned(f, f.shown, QPointF(10, -10));
        QVERIFY(std::fabs(p.x0 + 1) < 1e-9 && std::fabs(p.y0 + 1) < 1e-9);
        // the range is kept per node until reset
        set_plot_range(NodeId{99}, in);
        QVERIFY(plot_range(NodeId{99}).has_value());
        set_plot_range(NodeId{99}, std::nullopt);
        QVERIFY(!plot_range(NodeId{99}).has_value());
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
        // the keys of the canvas (the Edit menu has no "New …" items any more)
        const auto press = [&](Qt::Key k) {
            w->view()->setFocus();
            QTest::keyClick(w->view(), k);
        };
        // `m`: a box editor with "message " in it, the cursor at the end
        press(Qt::Key_M);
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
        for (const Qt::Key k : {Qt::Key_B, Qt::Key_T, Qt::Key_C})
            press(k);
        w->poll();
        const auto &nodes = w->session()->snapshot.nodes;
        QCOMPARE(nodes.size(), std::size_t{4});
        QCOMPARE(QString::fromStdString(nodes[1].ty), QString("button"));
        QCOMPARE(QString::fromStdString(nodes[2].ty), QString("toggle"));
        QCOMPARE(QString::fromStdString(nodes[3].ty), QString("note"));
        // i f s d l: the number boxes, a slider, a dial, an LED
        for (const Qt::Key k : {Qt::Key_I, Qt::Key_F, Qt::Key_S, Qt::Key_D, Qt::Key_L})
            press(k);
        w->poll();
        QCOMPARE(nodes.size(), std::size_t{9});
        QCOMPARE(QString::fromStdString(nodes[4].ty), QString("number"));
        QVERIFY(nodes[4].attrs.contains("int")); // an integer box
        QVERIFY(!nodes[5].attrs.contains("int"));
        QCOMPARE(QString::fromStdString(nodes[6].ty), QString("slider"));
        QCOMPARE(QString::fromStdString(nodes[7].ty), QString("knob"));
        QCOMPARE(QString::fromStdString(nodes[8].ty), QString("led"));
    }

    // ------------------------------------------------------------------ the panel mode (M12-04)

    static void click_pill(MainWindow &w, ModePill::Part part)
    {
        QTest::mouseClick(w.mode_pill(), Qt::LeftButton, {},
                          w.mode_pill()->part_rect(part).center());
    }

    void panel_is_a_mode_of_the_window_with_windows_of_its_own()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->mode() == ModePill::Mode::Patch);
        QVERIFY(w->panel_view() != nullptr);
        QVERIFY(w->palette_window()->isVisible());
        QVERIFY(!w->widgets_window()->isVisible());
        click_pill(*w, ModePill::Part::Panel);
        // the panel fills the same window; no second window
        QVERIFY(w->mode() == ModePill::Mode::Panel);
        QVERIFY(w->panel_window() == nullptr);
        QCOMPARE(w->shell()->stack()->currentWidget(), static_cast<QWidget *>(w->panel_view()));
        QTRY_COMPARE(w->panel_view()->size(), w->shell()->size());
        QVERIFY(w->mode_pill()->mode() == ModePill::Mode::Panel);
        // Widgets instead of Palette, at x = 8, y = 42, 220 wide, while the panel is edited
        // (Arrange); the inspector stays
        QVERIFY(!w->palette_window()->isVisible());
        QVERIFY(!w->widgets_window()->isVisible()); // the panel starts locked
        w->trigger("view.run_mode");
        QVERIFY(w->widgets_window()->isVisible());
        QCOMPARE(w->widgets_window()->pos(), QPoint(8, 42));
        QCOMPARE(w->widgets_window()->width(), 220);
        QCOMPARE(w->widgets_window()->caption(), QString());
        QVERIFY(w->inspector_window()->isVisible() || w->inspector_window()->shown());
        // the inspector has a layout of its own in each mode
        w->inspector_window()->place(QRect(300, 120, 280, 200));
        click_pill(*w, ModePill::Part::Patch);
        QVERIFY(w->mode() == ModePill::Mode::Patch);
        QCOMPARE(w->shell()->stack()->currentWidget(), static_cast<QWidget *>(w->view()));
        QVERIFY(w->palette_window()->isVisible());
        QVERIFY(!w->widgets_window()->isVisible());
        QVERIFY(w->inspector_window()->x() != 300); // its place in the patch mode
        QVERIFY(w->settings().layout.contains("panel.inspector"));
        QCOMPARE(w->settings().layout.at("panel.inspector").x, 300);
        click_pill(*w, ModePill::Part::Panel);
        QCOMPARE(w->inspector_window()->pos(), QPoint(300, 120)); // and in the panel mode
        // closing the Widgets window is not closing the palette
        click_part(w->widgets_window(), FloatingWindow::Part::Close);
        QVERIFY(!w->widgets_window()->isVisible());
        QVERIFY(w->palette_window()->shown());
        click_pill(*w, ModePill::Part::Patch);
        QVERIFY(w->palette_window()->isVisible());
    }

    void the_widgets_window_puts_widgets_on_the_panel_and_takes_them_off()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        auto &e = *w->editor();
        e.add_object("toggle", {0, 0});
        w->poll();
        const NodeId t = *e.selection.begin();
        e.add_object("slider", {0, 60});
        w->poll();
        const NodeId sl = *e.selection.begin();
        e.add_object("print", {0, 120}); // not a widget
        w->poll();
        click_pill(*w, ModePill::Part::Panel);
        w->poll();
        WidgetsList *list = w->widgets_list();
        QCOMPARE(list->row_count(), std::size_t{2});
        QVERIFY(list->checkbox(t) != nullptr && list->checkbox(sl) != nullptr);
        QVERIFY(!list->checkbox(t)->isChecked());
        QVERIFY(list->checkbox(t)->isEnabled()); // the editor may flip the flag
        // the flag puts the widget on the panel; no Arrange needed
        QVERIFY(!w->panel_canvas()->arrange);
        list->checkbox(t)->click();
        w->poll();
        w->poll();
        QVERIFY(w->session()->snapshot.node(t)->panel.has_value());
        QVERIFY(list->checkbox(t)->isChecked());
        QCOMPARE(w->panel_canvas()->panel_nodes().size(), std::size_t{1});
        list->checkbox(t)->click();
        w->poll();
        w->poll();
        QVERIFY(!w->session()->snapshot.node(t)->panel.has_value());
        // a row selects the widget (the inspector shows it); "Go to patch" leaves the mode
        list->checkbox(sl)->click();
        w->poll();
        w->poll();
        QTest::mouseClick(list->row_widget(sl), Qt::LeftButton, {}, QPoint(40, 10));
        w->poll();
        QCOMPARE(w->panel_canvas()->selected, std::optional<NodeId>(sl));
        QVERIFY(e.selection == std::set<NodeId>{sl});
        QVERIFY(w->inspector_window()->caption().contains("slider"));
        // the button for notes is there; an editor may press it (M12-05)
        QVERIFY(list->note_button() != nullptr);
        QVERIFY(list->note_button()->isEnabled());
        QTest::mouseClick(list->go_button(), Qt::LeftButton);
        QVERIFY(w->mode() == ModePill::Mode::Patch);
        // a viewer sees the list but cannot flip the flags
        auto v = window(protocol::Role::Viewer);
        click_pill(*v, ModePill::Part::Panel);
        v->poll();
        QVERIFY(!v->widgets_list()->checkbox(sl) || !v->widgets_list()->checkbox(sl)->isEnabled());
    }

    void locking_hides_the_palette_and_the_inspector()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *pal = w->palette_window();
        FloatingWindow *ins = w->inspector_window();
        FloatingWindow *widgets = w->shell()->window(QStringLiteral("widgets"));
        w->editor()->add_object("bang", {0, 0});
        w->poll();
        QVERIFY(pal->isVisible());
        QVERIFY(ins->isVisible());
        const QString shot = QString::fromUtf8(qgetenv("HY_SHOT")); // for a look by eye
        if (!shot.isEmpty())
            w->grab().save(shot + "-unlocked.png");
        w->trigger("view.run_mode"); // the patch is locked: the editing windows step aside
        QVERIFY(!pal->isVisible());
        QVERIFY(!ins->isVisible());
        if (!shot.isEmpty())
            w->grab().save(shot + "-locked.png");
        w->poll(); // and stay aside on the next tick
        QVERIFY(!pal->isVisible());
        w->trigger("view.run_mode");
        QVERIFY(pal->isVisible());
        QVERIFY(ins->isVisible());
        // the panel starts locked: no Inspector and no Widgets until Arrange (owner, 2026-12-03)
        click_pill(*w, ModePill::Part::Panel);
        QVERIFY(!widgets->isVisible());
        QVERIFY(!ins->isVisible());
        w->trigger("view.run_mode");
        QVERIFY(w->panel_canvas()->arrange);
        QVERIFY(ins->isVisible());
        QVERIFY(widgets->isVisible());
        QVERIFY(!pal->isVisible()); // the patch's palette belongs to the patch mode
        w->trigger("view.run_mode");
        QVERIFY(!widgets->isVisible());
        QVERIFY(!ins->isVisible());
        // a window closed by hand stays closed after unlocking
        click_pill(*w, ModePill::Part::Patch);
        QVERIFY(pal->isVisible());
        w->trigger("view.palette");
        QVERIFY(!pal->isVisible());
        w->trigger("view.run_mode");
        w->trigger("view.run_mode");
        QVERIFY(!pal->isVisible());
    }

    void the_lock_key_is_set_in_the_settings()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->activateWindow(); // shortcuts need the active window
        QVERIFY(QTest::qWaitForWindowActive(w.get()));
        QCOMPARE(w->lock_key(), QKeySequence(QStringLiteral("Ctrl+E")));
        w->set_lock_key(QKeySequence(QStringLiteral("F4")));
        QCOMPARE(w->action("view.run_mode")->shortcut(), QKeySequence(QStringLiteral("F4")));
        QCOMPARE(w->view()->lock_key(), QKeySequence(QStringLiteral("F4")));
        // the new key locks and unlocks the patch; the old one does nothing now
        QTest::keyClick(w.get(), Qt::Key_F4);
        QVERIFY(w->editor()->run_mode);
        QVERIFY(!w->palette_window()->isVisible());
        const QString shot = QString::fromUtf8(qgetenv("HY_SHOT")); // for a look by eye
        if (!shot.isEmpty())
            w->grab(QRect(0, 0, 360, 80)).save(shot + "-f4-locked.png");
        QTest::keyClick(w.get(), Qt::Key_F4);
        QVERIFY(!w->editor()->run_mode);
        QTest::keyClick(w->view(), Qt::Key_E, Qt::ControlModifier);
        QVERIFY(!w->editor()->run_mode);
        // and the panel
        click_pill(*w, ModePill::Part::Panel);
        QVERIFY(!w->panel_canvas()->arrange);
        QTest::keyClick(w.get(), Qt::Key_F4);
        QVERIFY(w->panel_canvas()->arrange);
        QTest::keyClick(w.get(), Qt::Key_F4);
        QVERIFY(!w->panel_canvas()->arrange);
        // the detached panel's window takes it too
        w->trigger("view.detach_panel");
        QVERIFY(w->panel_window() != nullptr);
        w->panel_window()->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w->panel_window()));
        QTest::keyClick(w->panel_window(), Qt::Key_F4);
        QVERIFY(w->panel_canvas()->arrange);
        w->trigger("view.detach_panel");
        // what is taken is named; Esc and empty are refused
        QCOMPARE(w->key_owner(QKeySequence(QStringLiteral("Ctrl+S"))), QString("Save"));
        QVERIFY(!w->key_owner(QKeySequence(QStringLiteral("N"))).isEmpty());
        QVERIFY(w->key_owner(QKeySequence(QStringLiteral("Ctrl+L"))).isEmpty());
        LockKeyDialog d(w->lock_key(), [&w](const QKeySequence &k) { return w->key_owner(k); });
        QVERIFY(d.ok()->isEnabled());
        d.edit()->setKeySequence(QKeySequence(QStringLiteral("Ctrl+S")));
        QVERIFY(!d.ok()->isEnabled());
        QVERIFY(d.problem().contains(QStringLiteral("Save")));
        if (!shot.isEmpty()) {
            d.show();
            d.grab().save(shot + "-dialog-taken.png");
        }
        d.edit()->setKeySequence(QKeySequence(Qt::Key_Escape));
        QVERIFY(!d.ok()->isEnabled());
        d.edit()->setKeySequence(QKeySequence(QStringLiteral("Ctrl+L")));
        QVERIFY(d.ok()->isEnabled());
        QCOMPARE(d.key(), QKeySequence(QStringLiteral("Ctrl+L")));
        w->set_lock_key(QKeySequence(QStringLiteral("Ctrl+E")));
    }

    void ctrl_e_arranges_and_locks_the_panel_and_arrange_creates_nothing()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->activateWindow(); // shortcuts need the active window
        QVERIFY(QTest::qWaitForWindowActive(w.get()));
        w->editor()->add_object("toggle", {0, 0});
        w->poll();
        const NodeId t = *w->editor()->selection.begin();
        w->session()->place_on_panel(t, {24, 24});
        w->poll();
        w->poll();
        click_pill(*w, ModePill::Part::Panel);
        auto *pc = w->panel_canvas();
        // the panel starts locked: the run button is lit, Run mode is checked
        QVERIFY(!pc->arrange);
        QVERIFY(w->mode_pill()->run());
        QVERIFY(w->action("view.run_mode")->isChecked());
        // the button (and Ctrl+E) arranges: in the panel mode it is the panel's lock
        QTest::mouseClick(w->mode_pill(), Qt::LeftButton, {},
                          w->mode_pill()->part_rect(ModePill::Part::Run).center());
        QVERIFY(pc->arrange);
        QVERIFY(!w->mode_pill()->run());
        QVERIFY(!w->editor()->run_mode); // the patch's own lock is untouched
        QTest::keyClick(w.get(), Qt::Key_E, Qt::ControlModifier);
        QVERIFY(!pc->arrange);
        QVERIFY(w->mode_pill()->run());
        QTest::keyClick(w.get(), Qt::Key_E, Qt::ControlModifier);
        QVERIFY(pc->arrange);
        // the right button offers only "Remove from panel": nothing is created from the panel
        QTRY_VERIFY(w->panel_view()->width() > 300);
        w->panel_view()->grab(); // the sheet is fitted when it is painted
        const Rect r = pc->rect_of(*w->session()->snapshot.node(t));
        const QPoint over(static_cast<int>(r.x + 2), static_cast<int>(r.y + 2));
        const QStringList offered = w->panel_view()->context_actions(over);
        QCOMPARE(offered, QStringList{"Remove from panel"});
        QVERIFY(w->panel_view()->context_actions(QPoint(5, 5)).isEmpty()); // off the widgets: none
        QTest::mouseClick(w->mode_pill(), Qt::LeftButton, {},
                          w->mode_pill()->part_rect(ModePill::Part::Run).center()); // locked again
        QVERIFY(w->panel_view()->context_actions(over).isEmpty()); // nothing in run mode
        QTest::mouseClick(w->mode_pill(), Qt::LeftButton, {},
                          w->mode_pill()->part_rect(ModePill::Part::Run).center());
        // on a viewer's panel nothing is arranged
        auto v = window(protocol::Role::Viewer);
        click_pill(*v, ModePill::Part::Panel);
        v->trigger("view.run_mode");
        QVERIFY(!v->panel_canvas()->arrange);
    }

    void the_sheet_is_the_whole_window_at_one_to_one()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        click_pill(*w, ModePill::Part::Panel);
        QTRY_COMPARE(w->panel_view()->size(), w->shell()->size());
        auto *pc = w->panel_canvas();
        const Look look = w->view()->look();
        // the sheet is the window at 1:1 from its corner (owner, 2026-12-03): no margins, rulers
        // or hatching; the colour of the canvas all over
        w->panel_view()->grab(); // fits
        QCOMPARE(pc->zoom, 1.0f);
        QCOMPARE(pc->to_screen({0, 0}), (Vec2{0, 0}));
        QCOMPARE(pc->sheet_size(), (Vec2{static_cast<float>(w->panel_view()->width()),
                                         static_cast<float>(w->panel_view()->height())}));
        const QImage img = w->panel_view()->grab().toImage();
        const QColor sheet(look.bg.r, look.bg.g, look.bg.b);
        int plain = 0;
        for (int y = 400; y < 420; ++y)
            for (int x = 400; x < 440; ++x)
                plain += img.pixelColor(x, y) == sheet;
        QVERIFY2(plain > 700, qPrintable(QString::number(plain)));
        QCOMPARE(img.pixelColor(img.width() - 3, img.height() / 2), sheet); // up to the edge
        // widgets keep their meaning at any scale: a click on a toggle operates it
        w->editor()->add_object("toggle", {0, 0});
        w->poll();
        const NodeId t = *w->editor()->selection.begin();
        w->session()->place_on_panel(t, {24, 24});
        w->poll();
        w->poll();
        w->panel_view()->grab();
        const Rect r = pc->rect_of(*w->session()->snapshot.node(t));
        QCOMPARE(r.w, 24.0f); // 1:1
        QTest::mouseClick(w->panel_view(), Qt::LeftButton, {},
                          QPoint(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2)));
        hub.flush(engine, hub::Hub::Clock::now() + std::chrono::seconds(2));
        w->poll();
        QCOMPARE(w->session()->ui_states.at(t), Value::from(true));
    }

    void present_shows_only_the_sheet_full_screen_and_esc_leaves()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        // present is a thing of the panel mode
        w->set_present(true);
        QVERIFY(!w->presenting());
        click_pill(*w, ModePill::Part::Panel);
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w.get()));
        QTest::keyClick(w.get(), Qt::Key_F11);
        QVERIFY(w->presenting());
        QVERIFY(w->isFullScreen());
        // nothing over the sheet: no menu button, no switch, no windows, no log
        QVERIFY(!w->menu_button()->isVisible());
        QVERIFY(!w->mode_pill()->isVisible());
        QVERIFY(!w->log_mark()->isVisible());
        QVERIFY(!w->widgets_window()->isVisible());
        QVERIFY(!w->inspector_window()->isVisible());
        QVERIFY(w->panel_canvas()->present);
        QVERIFY(!w->panel_canvas()->arrange);
        // no rulers and no hatching: the whole view is the colour of the canvas
        const QImage img = w->panel_view()->grab().toImage();
        const Rgba bg = w->view()->look().bg;
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 24; ++x)
                QCOMPARE(img.pixelColor(x, y), QColor(bg.r, bg.g, bg.b));
        QCOMPARE(img.pixelColor(3, 3), QColor(bg.r, bg.g, bg.b));
        QCOMPARE(img.pixelColor(img.width() - 4, img.height() - 4), QColor(bg.r, bg.g, bg.b));
        // Esc leaves; the chrome is back
        QTest::keyClick(w.get(), Qt::Key_Escape);
        QVERIFY(!w->presenting());
        QVERIFY(!w->isFullScreen());
        QVERIFY(w->menu_button()->isVisible());
        QVERIFY(w->mode_pill()->isVisible());
        QVERIFY(!w->widgets_window()->isVisible()); // locked: the Widgets list is away
        // and F11 again; leaving the mode leaves present
        QTest::keyClick(w.get(), Qt::Key_F11);
        QVERIFY(w->presenting());
        w->set_mode(ModePill::Mode::Patch);
        QVERIFY(!w->presenting());
        // `hy-editor --present`: the main window shows only the panel
        w->open_panel(true);
        QVERIFY(w->presenting());
        QVERIFY(w->mode() == ModePill::Mode::Panel);
        w->set_present(false);
    }

    void the_panel_detaches_into_a_window_of_its_own_and_comes_back()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(!w->action("view.detach_panel")->isChecked());
        QCOMPARE(w->action("view.detach_panel")->shortcut(), QKeySequence("F2"));
        PanelView *view = w->panel_view();
        // View → Detach panel (F2)
        w->trigger("view.detach_panel");
        PanelWindow *pw = w->panel_window();
        QVERIFY(pw != nullptr);
        QVERIFY(pw->isVisible());
        QVERIFY(w->action("view.detach_panel")->isChecked());
        QVERIFY(w->panel_view() == view); // the same view
        QCOMPARE(view->window(), static_cast<QWidget *>(pw));
        QVERIFY(w->mode() == ModePill::Mode::Patch);
        // the segment "Panel" raises the window while the panel is detached
        pw->hide();
        click_pill(*w, ModePill::Part::Panel);
        QVERIFY(pw->isVisible());
        QVERIFY(w->mode() == ModePill::Mode::Patch);
        // Ctrl+E in the window arranges the panel; the corner of the view says which mode
        const auto shortcuts = pw->findChildren<QShortcut *>();
        QVERIFY(!shortcuts.isEmpty());
        QCOMPARE(shortcuts.front()->key(), QKeySequence("Ctrl+E"));
        QVERIFY(!w->panel_canvas()->arrange);
        shortcuts.front()->activated();
        QVERIFY(w->panel_canvas()->arrange);
        // F11 in the window: its own full screen; Esc leaves
        pw->show();
        pw->set_present(true);
        QVERIFY(pw->presenting());
        QTest::keyClick(pw, Qt::Key_Escape);
        QVERIFY(!pw->presenting());
        // close the window: the panel is attached again
        pw->close();
        QTRY_VERIFY(w->panel_window() == nullptr);
        QVERIFY(!w->action("view.detach_panel")->isChecked());
        QCOMPARE(view->parentWidget(), static_cast<QWidget *>(w->shell()->stack()));
        QVERIFY(w->panel_view() == view);
        click_pill(*w, ModePill::Part::Panel);
        QVERIFY(w->mode() == ModePill::Mode::Panel);
        QVERIFY(view->isVisible());
        // F2 again, and `--panel` does the same
        w->trigger("view.detach_panel");
        QVERIFY(w->panel_window() != nullptr);
        QVERIFY(w->mode() == ModePill::Mode::Patch); // detaching leaves the mode
        w->trigger("view.detach_panel");
        QVERIFY(w->panel_window() == nullptr);
        w->open_panel(false);
        QVERIFY(w->panel_window() != nullptr);
    }

    // ------------------------------------------------------------------ notes on the panel
    // (M12-05)

    /// The panel mode, arranged and fitted, ready for double clicks.
    static void to_arranged_panel(MainWindow &w)
    {
        click_pill(w, ModePill::Part::Panel);
        w.trigger("view.run_mode"); // arrange
        w.panel_view()->grab();     // fits the sheet
    }
    static const protocol::NodeView *the_note(MainWindow &w)
    {
        for (const auto &n : w.session()->snapshot.nodes)
            if (n.ty == "note")
                return &n;
        return nullptr;
    }

    // Arrange with the mouse: a widget moves, its corner resizes it; the wheel does nothing
    void widgets_on_the_panel_are_dragged_and_resized_and_the_wheel_does_nothing()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("slider", {0, 0});
        w->poll();
        const NodeId id = *w->editor()->selection.begin();
        w->session()->req(protocol::req::SetPanel{id, PanelPlacement{{400, 300}, {140, 22}}});
        w->poll();
        to_arranged_panel(*w);
        for (int i = 0; i < 3; ++i)
            w->poll();
        auto *pc = w->panel_canvas();
        auto *pv = w->panel_view();
        const auto drag = [&](QPoint a, QPoint b) {
            QTest::mousePress(pv, Qt::LeftButton, {}, a);
            for (int i = 1; i <= 4; ++i) {
                const QPoint p = a + (b - a) * i / 4;
                QMouseEvent mv(QEvent::MouseMove, QPointF(p), pv->mapToGlobal(QPointF(p)),
                               Qt::NoButton, Qt::LeftButton, {});
                QApplication::sendEvent(pv, &mv);
                w->poll();
            }
            QTest::mouseRelease(pv, Qt::LeftButton, {}, b);
            for (int i = 0; i < 3; ++i)
                w->poll();
        };
        Rect r = pc->rect_of(*w->session()->snapshot.node(id));
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QVERIFY(QApplication::activePopupWidget() == nullptr);
        drag(mid, mid + QPoint(60, 40));
        QCOMPARE(w->session()->snapshot.node(id)->panel->pos[0], 460.0f);
        QCOMPARE(w->session()->snapshot.node(id)->panel->pos[1], 340.0f);
        // the lower right corner resizes
        r = pc->rect_of(*w->session()->snapshot.node(id));
        const QPoint corner(static_cast<int>(r.x + r.w - 3), static_cast<int>(r.y + r.h - 3));
        drag(corner, corner + QPoint(60, 20));
        QCOMPARE(w->session()->snapshot.node(id)->panel->size[0], 200.0f);
        QCOMPARE(w->session()->snapshot.node(id)->panel->size[1], 42.0f);
        // the wheel neither zooms nor scrolls the panel
        const Vec2 before = pc->to_screen({0, 0});
        const QPointF at(300, 300);
        for (const QPoint delta : {QPoint(0, 120), QPoint(0, -120), QPoint(120, 0)}) {
            QWheelEvent wheel(at, pv->mapToGlobal(at), {}, delta, Qt::NoButton, {},
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(pv, &wheel);
        }
        pv->grab(); // fits
        QCOMPARE(pc->user_zoom, 1.0f);
        QCOMPARE(pc->zoom, 1.0f);
        QCOMPARE(pc->to_screen({0, 0}), before);
    }

    void a_double_click_on_the_sheet_makes_a_note_and_opens_the_editor_over_it()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        to_arranged_panel(*w);
        QVERIFY(w->panel_view()->note_editor() == nullptr);
        // not in Arrange nothing happens
        w->trigger("view.run_mode");
        QTest::mouseDClick(w->panel_view(), Qt::LeftButton, {}, QPoint(300, 200));
        for (int i = 0; i < 4; ++i)
            w->poll();
        QVERIFY(the_note(*w) == nullptr);
        w->trigger("view.run_mode");
        // a double click on the bare sheet
        QTest::mouseDClick(w->panel_view(), Qt::LeftButton, {}, QPoint(300, 200));
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->panel_view()->note_editor() != nullptr), 3000);
        const auto *note = the_note(*w);
        QVERIFY(note != nullptr);
        QVERIFY(note->panel.has_value());
        // at a point of the grid of 20 panel units, 300 wide, one line high
        QCOMPARE(std::fmod(note->panel->pos[0], 20.0f), 0.0f);
        QCOMPARE(std::fmod(note->panel->pos[1], 20.0f), 0.0f);
        QCOMPARE(note->panel->size, (std::array<float, 2>{300, 31}));
        // the editor lies over the note and says what to do
        NoteEditor *ed = w->panel_view()->note_editor();
        const Rect r = w->panel_canvas()->rect_of(*note);
        QCOMPARE(ed->x(), static_cast<int>(r.x));
        QCOMPARE(ed->y(), static_cast<int>(r.y));
        QCOMPARE(ed->width(), static_cast<int>(r.w));
        QCOMPARE(ed->placeholderText(), QString("Type a note…"));
        QVERIFY(ed->hasFocus() || ed->isVisible());
        // the note is selected: the inspector shows it, and the format bar stands over it
        QCOMPARE(w->panel_canvas()->selected, std::optional<NodeId>(note->id));
        QVERIFY(w->panel_view()->note_bar()->isVisible());
        QVERIFY(w->panel_view()->note_bar()->y() < ed->y() ||
                w->panel_view()->note_bar()->y() > ed->y());
        QCOMPARE(w->panel_view()->note_bar()->current_size(), 0); // S: a paragraph
        // write: three lines make the editor grow
        const int h0 = ed->height();
        QTest::keyClicks(ed, "Hello");
        QTest::keyClick(ed, Qt::Key_Return);
        QTest::keyClicks(ed, "second line");
        QTest::keyClick(ed, Qt::Key_Return);
        QTest::keyClicks(ed, "third");
        QTRY_VERIFY(ed->height() > h0 + 10);
        // Esc is "done": the text and the measured height are sent
        QTest::keyClick(ed, Qt::Key_Escape);
        QVERIFY(w->panel_view()->note_editor() == nullptr);
        for (int i = 0; i < 4; ++i)
            w->poll();
        const auto *done = the_note(*w);
        QVERIFY(note_markdown(*done).find("Hello") != std::string::npos);
        QVERIFY(note_markdown(*done).find("third") != std::string::npos);
        QVERIFY2(done->panel->size[1] > 45,
                 qPrintable(QString::number(static_cast<double>(done->panel->size[1]))));
        QCOMPARE(done->panel->size[0], 300.0f); // the width is the user's
        // a click anywhere else is "done" too: write again with a double click on the note
        QTest::mouseDClick(w->panel_view(), Qt::LeftButton, {},
                           QPoint(static_cast<int>(r.x + 20), static_cast<int>(r.y + 10)));
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->panel_view()->note_editor() != nullptr), 2000);
        QTest::keyClicks(w->panel_view()->note_editor(), " more");
        QTest::mouseClick(w->panel_view(), Qt::LeftButton, {},
                          QPoint(w->panel_view()->width() - 30, w->panel_view()->height() - 30));
        QVERIFY(w->panel_view()->note_editor() == nullptr);
        for (int i = 0; i < 4; ++i)
            w->poll();
        QVERIFY(note_markdown(*the_note(*w)).find("more") != std::string::npos);
        // a viewer cannot write on the panel
        auto v = window(protocol::Role::Viewer);
        click_pill(*v, ModePill::Part::Panel);
        QTest::mouseDClick(v->panel_view(), Qt::LeftButton, {}, QPoint(300, 200));
        QVERIFY(v->panel_view()->note_editor() == nullptr);
    }

    void the_format_bar_sets_the_size_of_a_paragraph_the_tone_and_deletes_the_note()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        to_arranged_panel(*w);
        QTest::mouseDClick(w->panel_view(), Qt::LeftButton, {}, QPoint(300, 200));
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->panel_view()->note_editor() != nullptr), 3000);
        NoteBar *bar = w->panel_view()->note_bar();
        NoteEditor *ed = w->panel_view()->note_editor();
        QCOMPARE(bar->size(), QSize(236, 28));
        // the sizes: S is a paragraph, M ###, L ##, XL #; they act on the paragraph being written
        QTest::keyClicks(ed, "Title");
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->size_rect(2).center()); // L
        QCOMPARE(ed->size(), 2);
        QTest::keyClick(ed, Qt::Key_Return); // a heading is left behind by Enter
        QTest::keyClicks(ed, "body text");
        QCOMPARE(ed->size(), 0);
        QVERIFY(bar->current_size() >= 0);
        QTest::keyClick(ed, Qt::Key_Escape);
        for (int i = 0; i < 4; ++i)
            w->poll();
        const auto *n = the_note(*w);
        QVERIFY2(QString::fromStdString(note_markdown(*n)).startsWith("## Title"),
                 qPrintable(QString::fromStdString(note_markdown(*n))));
        QVERIFY(QString::fromStdString(note_markdown(*n)).contains("body text"));
        QCOMPARE(note_heading_level(note_markdown(*n)), 2);
        // the four sizes differ clearly: the taller the heading, the taller the text
        std::vector<double> heights;
        for (const int level : {0, 3, 2, 1})
            heights.push_back(
                note_text_height(QString::fromStdString(note_with_heading("Title", level)), 300));
        QVERIFY(heights[0] < heights[1] && heights[1] < heights[2] && heights[2] < heights[3]);
        // not writing, a selected note: the bar stands over it; XL changes its first line
        const NodeId id = n->id;
        w->panel_canvas()->selected = id;
        w->panel_view()->refresh();
        QVERIFY(bar->isVisible());
        QCOMPARE(bar->current_size(), 2); // L: the title is `##`
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->size_rect(3).center());
        for (int i = 0; i < 4; ++i)
            w->poll();
        QCOMPARE(note_heading_level(note_markdown(*w->session()->snapshot.node(id))), 1);
        QVERIFY(note_markdown(*w->session()->snapshot.node(id)).find("body text") !=
                std::string::npos);
        // the height follows the larger title
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->session()->snapshot.node(id)->panel->size[1] > 60),
                                 2000);
        // the tone: three dots, the text, weak and dim
        QCOMPARE(bar->tone(), QString("text"));
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->tone_rect(1).center());
        for (int i = 0; i < 4; ++i)
            w->poll();
        QCOMPARE(QString::fromStdString(note_tone(*w->session()->snapshot.node(id))),
                 QString("weak"));
        w->panel_view()->refresh();
        QCOMPARE(bar->tone(), QString("weak"));
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->tone_rect(2).center());
        for (int i = 0; i < 4; ++i)
            w->poll();
        QCOMPARE(QString::fromStdString(note_tone(*w->session()->snapshot.node(id))),
                 QString("dim"));
        // the bin deletes the node; undo brings it back
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->bin_rect().center());
        for (int i = 0; i < 4; ++i)
            w->poll();
        QVERIFY(w->session()->snapshot.node(id) == nullptr);
        QVERIFY(!bar->isVisible());
        w->trigger("edit.undo");
        for (int i = 0; i < 4; ++i)
            w->poll();
        QVERIFY(w->session()->snapshot.node(id) != nullptr);
    }

    void a_selected_note_has_dimensions_and_side_markers_and_no_frame_or_chip()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("note", {0, 0});
        w->poll();
        const NodeId id = *w->editor()->selection.begin();
        w->session()->req(
            protocol::req::SetAttr{id, "text", Value::string("A note\nof two lines")});
        w->session()->req(protocol::req::SetPanel{id, PanelPlacement{{100, 80}, {300, 50}}});
        w->poll();
        w->poll();
        to_arranged_panel(*w);
        auto *pc = w->panel_canvas();
        const Look look = w->view()->look();
        const auto selection_pixels = [&](const QRect &around) {
            const QImage img = w->panel_view()->grab().toImage();
            int n = 0;
            for (int y = std::max(0, around.top()); y < std::min(img.height(), around.bottom());
                 ++y)
                for (int x = std::max(0, around.left()); x < std::min(img.width(), around.right());
                     ++x)
                    n += img.pixelColor(x, y) ==
                         QColor(look.selection.r, look.selection.g, look.selection.b);
            return n;
        };
        const Rect r = pc->rect_of(*w->session()->snapshot.node(id));
        const QRect around(static_cast<int>(r.x) - 10, static_cast<int>(r.y) - 10,
                           static_cast<int>(r.w) + 100, static_cast<int>(r.h) + 20);
        // not selected: the text alone, nothing of the selection near it
        QCOMPARE(selection_pixels(around), 0);
        // a click selects it: two markers at the sides, the width under it and the height beside
        QTest::mouseClick(w->panel_view(), Qt::LeftButton, {},
                          QPoint(static_cast<int>(r.x + 20), static_cast<int>(r.y + 10)));
        QCOMPARE(pc->selected, std::optional<NodeId>(id));
        QVERIFY(w->panel_view()->note_bar()->isVisible());
        const Rect now = pc->rect_of(*w->session()->snapshot.node(id));
        const int left = static_cast<int>(now.x), right_edge = static_cast<int>(now.right()),
                  top = static_cast<int>(now.y), bottom = static_cast<int>(now.bottom());
        const int below = w->panel_view()->note_bar()->y() > top ? 50 : 16;
        const QRect width_line(left + 7, static_cast<int>(now.bottom()) + below,
                               right_edge - left - 14, 1);
        QCOMPARE(selection_pixels(width_line.adjusted(0, 0, 1, 1)), width_line.width());
        const QRect height_line(static_cast<int>(now.right()) + 26, top + 7, 1, bottom - top - 14);
        QVERIFY(selection_pixels(height_line.adjusted(0, 0, 1, 1)) >= height_line.height() - 1);
        for (const int x : {left, right_edge}) // the markers, 7 x 7 at the middle of the sides
            QVERIFY(selection_pixels(QRect(x - 5, (top + bottom) / 2 - 5, 11, 11)) > 6);
        // no frame along the top edge, no chip beside the note
        QCOMPARE(selection_pixels(QRect(left + 8, top - 1, right_edge - left - 16, 3)), 0);
        QCOMPARE(selection_pixels(QRect(right_edge + 40, top, 50, bottom - top)), 0);
        // the markers change the width
        const Rect rm = pc->note_marker(*w->session()->snapshot.node(id), false);
        const QPoint right(static_cast<int>(rm.x + rm.w / 2), static_cast<int>(rm.y + rm.h / 2));
        QTest::mousePress(w->panel_view(), Qt::LeftButton, {}, right);
        QTest::mouseMove(w->panel_view(), right + QPoint(60, 0));
        QTest::mouseRelease(w->panel_view(), Qt::LeftButton, {}, right + QPoint(60, 0));
        for (int i = 0; i < 4; ++i)
            w->poll();
        const float width = w->session()->snapshot.node(id)->panel->size[0];
        QVERIFY2(width > 300, qPrintable(QString::number(static_cast<double>(width))));
        // the text reflows: the height was measured again
        QTRY_VERIFY_WITH_TIMEOUT(
            (w->poll(), w->session()->snapshot.node(id)->panel->size[1] != 50.0f), 2000);
        // in Present: the text and nothing else, no frame, no bar, no clicks
        w->trigger("view.run_mode"); // lock
        w->set_present(true);
        QVERIFY(w->presenting());
        QCOMPARE(selection_pixels(QRect(0, 0, w->panel_view()->width(), w->panel_view()->height())),
                 0);
        QVERIFY(!w->panel_view()->note_bar()->isVisible());
        const Rect pr = pc->rect_of(*w->session()->snapshot.node(id));
        QTest::mouseClick(w->panel_view(), Qt::LeftButton, {},
                          QPoint(static_cast<int>(pr.x + 20), static_cast<int>(pr.y + 10)));
        QVERIFY(w->panel_view()->note_editor() == nullptr);
        w->set_present(false);
    }

    void the_widgets_window_lists_notes_and_its_note_button_writes_a_new_one()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("note", {0, 0});
        w->poll();
        const NodeId id = *w->editor()->selection.begin();
        w->session()->req(
            protocol::req::SetAttr{id, "text", Value::string("## Metronome and noise\nbody")});
        w->poll();
        click_pill(*w, ModePill::Part::Panel);
        w->poll();
        WidgetsList *list = w->widgets_list();
        QCOMPARE(list->row_count(), std::size_t{1});
        QCOMPARE(list->row_texts().front(), QString("Metronome and noise")); // its first line
        // the flag puts it on the panel, 300 wide; its height follows its text at once
        QVERIFY(list->checkbox(id) != nullptr);
        list->checkbox(id)->click();
        for (int i = 0; i < 6; ++i)
            w->poll();
        const auto *n = w->session()->snapshot.node(id);
        QVERIFY(n->panel.has_value());
        QCOMPARE(n->panel->size[0], 300.0f);
        w->panel_view()->grab();
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->session()->snapshot.node(id)->panel->size[1] > 40),
                                 2000);
        // "+ Note": a new note at the free place, opened for writing
        QVERIFY(list->note_button()->isEnabled());
        QTest::mouseClick(list->note_button(), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->panel_view()->note_editor() != nullptr), 3000);
        int notes = 0;
        for (const auto &m : w->session()->snapshot.nodes)
            notes += m.ty == "note";
        QCOMPARE(notes, 2);
        // the new note is under the first one with the usual gap
        float lowest_first = 0;
        const auto *first = w->session()->snapshot.node(id);
        lowest_first = first->panel->pos[1] + first->panel->size[1];
        for (const auto &m : w->session()->snapshot.nodes)
            if (m.ty == "note" && m.id != id)
                QVERIFY(m.panel->pos[1] >= lowest_first);
        QTest::keyClicks(w->panel_view()->note_editor(), "second");
        QTest::keyClick(w->panel_view()->note_editor(), Qt::Key_Escape);
        for (int i = 0; i < 4; ++i)
            w->poll();
        QCOMPARE(list->row_count(), std::size_t{2});
        // a viewer has no Note button to press
        auto v = window(protocol::Role::Viewer);
        click_pill(*v, ModePill::Part::Panel);
        v->poll();
        QVERIFY(!v->widgets_list()->note_button()->isEnabled());
    }

    void a_note_made_on_the_panel_shows_in_the_patch()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("metro 100", {40, 40});
        w->poll();
        w->editor()->view.offset = {-3000, -2000}; // the user looks far from the origin
        click_pill(*w, ModePill::Part::Panel);
        w->poll();
        QTest::mouseClick(w->widgets_list()->note_button(), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT((w->poll(), w->panel_view()->note_editor() != nullptr), 3000);
        QTest::keyClicks(w->panel_view()->note_editor(), "panel note");
        QTest::keyClick(w->panel_view()->note_editor(), Qt::Key_Escape);
        for (int i = 0; i < 4; ++i)
            w->poll();
        click_pill(*w, ModePill::Part::Patch);
        w->poll();
        const protocol::NodeView *note = nullptr;
        for (const auto &m : w->session()->snapshot.nodes)
            if (m.ty == "note")
                note = &m;
        QVERIFY(note != nullptr);
        // it lies where the patch view shows it, though the view was moved away from the origin
        const Rect r = node_rect(*note, w->editor()->view);
        QVERIFY(r.x >= 0 && r.y >= 0 && r.x + 20 < static_cast<float>(w->view()->width()) &&
                r.y + 20 < static_cast<float>(w->view()->height()));
    }

    void the_inspector_of_a_note_has_text_tone_and_panel_and_no_ports()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("note", {0, 0});
        w->poll();
        const NodeId id = *w->editor()->selection.begin();
        w->session()->req(protocol::req::SetAttr{id, "text", Value::string("# Hello")});
        w->poll();
        w->poll();
        InspectorView *in = w->inspector();
        QVERIFY(in->note_text_edit() != nullptr);
        QVERIFY(in->text_edit() == nullptr); // the box text is not a line: the Markdown is a box
        QCOMPARE(in->note_text_edit()->toPlainText(), QString("# Hello"));
        QCOMPARE(in->tone_box()->currentText(), QString("text"));
        QStringList sections;
        for (QLabel *l : in->findChildren<QLabel *>("section"))
            sections << l->text();
        QVERIFY(sections.contains("TEXT") && sections.contains("@TONE") &&
                sections.contains("PANEL"));
        QVERIFY(!sections.contains("INLETS") && !sections.contains("OUTLETS")); // no ports
        // the flag On panel works for a note now
        QVERIFY(in->on_panel_box() != nullptr);
        in->on_panel_box()->click();
        for (int i = 0; i < 4; ++i)
            w->poll();
        QVERIFY(w->session()->snapshot.node(id)->panel.has_value());
        QCOMPARE(w->session()->snapshot.node(id)->panel->size, (std::array<float, 2>{300, 31}));
        // the text: Ctrl+Enter sends it
        in->note_text_edit()->setPlainText("# Changed\nmore");
        QTest::keyClick(in->note_text_edit(), Qt::Key_Return, Qt::ControlModifier);
        for (int i = 0; i < 4; ++i)
            w->poll();
        QCOMPARE(QString::fromStdString(note_markdown(*w->session()->snapshot.node(id))),
                 QString("# Changed\nmore"));
        // the tone: the box sends @tone
        w->poll();
        in = w->inspector();
        in->tone_box()->setCurrentText("dim");
        QMetaObject::invokeMethod(in->tone_box(), "activated", Q_ARG(int, 2));
        for (int i = 0; i < 4; ++i)
            w->poll();
        QCOMPARE(QString::fromStdString(note_tone(*w->session()->snapshot.node(id))),
                 QString("dim"));
        // in the patch mode no x/y/w/h; in the panel mode there are, and "Show node in patch"
        QVERIFY(w->inspector()->panel_field(0) == nullptr);
        click_pill(*w, ModePill::Part::Panel);
        w->editor()->selection = {id};
        w->poll();
        w->poll();
        in = w->inspector();
        QVERIFY(in->panel_field(0) != nullptr);
        QCOMPARE(in->panel_field(2)->text(), QString("300"));
        in->panel_field(0)->setText("140");
        in->panel_field(1)->setText("38");
        in->panel_field(2)->setText("320");
        QTest::keyClick(in->panel_field(2), Qt::Key_Return);
        for (int i = 0; i < 4; ++i)
            w->poll();
        const auto *n = w->session()->snapshot.node(id);
        QCOMPARE(n->panel->pos, (std::array<float, 2>{140, 38}));
        QCOMPARE(n->panel->size[0], 320.0f);
        QVERIFY(w->inspector()->show_in_patch_button() != nullptr);
        QTest::mouseClick(w->inspector()->show_in_patch_button(), Qt::LeftButton);
        QVERIFY(w->mode() == ModePill::Mode::Patch);
        QVERIFY(w->editor()->selection == std::set<NodeId>{id});
    }

    void the_tone_colours_the_note_on_the_patch_and_a_widget_on_the_panel_has_a_sign_in_the_patch()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        const Look look = w->view()->look();
        w->editor()->add_object("note", {40, 40});
        w->poll();
        const NodeId id = *w->editor()->selection.begin();
        w->session()->req(protocol::req::SetAttr{id, "text", Value::string("Tone test")});
        w->session()->req(protocol::req::SetPanel{id, PanelPlacement{{20, 20}, {300, 31}}});
        w->poll();
        w->poll();
        // a note in the patch: its text takes the colour of the tone (the brightest text pixel)
        const auto brightest = [&](const QImage &img, const QRect &box) {
            int best = 0;
            for (int y = box.top(); y < box.bottom(); ++y)
                for (int x = box.left(); x < box.right(); ++x)
                    best = std::max(best, img.pixelColor(x, y).lightness());
            return best;
        };
        const Rect r = node_rect(*w->session()->snapshot.node(id), w->editor()->view);
        const QRect inside(static_cast<int>(r.x) + 16, static_cast<int>(r.y) + 14,
                           static_cast<int>(r.w) - 32, static_cast<int>(r.h) - 28);
        const int plain = brightest(w->view()->grab().toImage(), inside);
        w->session()->req(protocol::req::SetAttr{id, "tone", Value::symbol("dim")});
        w->poll();
        w->poll();
        const int dim = brightest(w->view()->grab().toImage(), inside);
        QVERIFY2(dim < plain, qPrintable(QStringLiteral("%1 vs %2").arg(dim).arg(plain)));
        QCOMPARE(plain, QColor(look.text.r, look.text.g, look.text.b).lightness());
        // a widget on the panel carries a sign of it under its lower right corner in the patch
        w->editor()->add_object("toggle", {300, 300});
        w->poll();
        const NodeId t = *w->editor()->selection.begin();
        w->editor()->clear_selection();
        w->poll();
        const Rect tr = node_rect(*w->session()->snapshot.node(t), w->editor()->view);
        const QRect under(static_cast<int>(tr.right()) - 14, static_cast<int>(tr.bottom()) + 2, 16,
                          14);
        const QImage before = w->view()->grab().toImage();
        w->session()->place_on_panel(t, {24, 24});
        w->poll();
        w->poll();
        const QImage after = w->view()->grab().toImage();
        int changed = 0;
        for (int y = under.top(); y < under.bottom(); ++y)
            for (int x = under.left(); x < under.right(); ++x)
                changed += before.pixel(x, y) != after.pixel(x, y);
        QVERIFY2(changed > 8, qPrintable(QString::number(changed)));
    }

    // ------------------------------------------------------------------ alignment on the panel
    // (M12-06)

    /// A slider put on the panel at a place; returns its id.
    static NodeId panel_widget(MainWindow &w, const char *type, float x, float y, float width,
                               float height)
    {
        w.editor()->add_object(type, {0, 0});
        w.poll();
        const NodeId id = *w.editor()->selection.begin();
        w.session()->req(protocol::req::SetPanel{id, PanelPlacement{{x, y}, {width, height}}});
        w.poll();
        w.poll();
        return id;
    }
    static QPoint centre_on_screen(MainWindow &w, NodeId id)
    {
        const Rect r = w.panel_canvas()->rect_of(*w.session()->snapshot.node(id));
        return QPoint(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
    }

    void shift_selects_widgets_on_the_panel_and_the_alignment_bar_acts_on_them()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        const NodeId a = panel_widget(*w, "slider", 40, 40, 100, 22);
        const NodeId b = panel_widget(*w, "slider", 200, 120, 100, 22);
        const NodeId c = panel_widget(*w, "slider", 360, 200, 100, 22);
        click_pill(*w, ModePill::Part::Panel);
        w->trigger("view.run_mode"); // arrange
        w->panel_view()->grab();
        PanelView *view = w->panel_view();
        AlignBar *bar = view->align_bar();
        QVERIFY(!bar->isVisible());
        // a click selects one; Shift adds
        QTest::mouseClick(view, Qt::LeftButton, {}, centre_on_screen(*w, a));
        QVERIFY(!bar->isVisible());
        QTest::mouseClick(view, Qt::LeftButton, Qt::ShiftModifier, centre_on_screen(*w, b));
        QVERIFY((w->editor()->selection == std::set<NodeId>{a, b}));
        QVERIFY(bar->isVisible());
        QCOMPARE(bar->size(), QSize(200, 28));
        QVERIFY(!bar->distribute_enabled()); // two are not enough
        QTest::mouseClick(view, Qt::LeftButton, Qt::ShiftModifier, centre_on_screen(*w, c));
        QVERIFY(bar->distribute_enabled());
        QVERIFY(bar->y() < view->height()); // over or under the group, inside the view
        // the first button: left. Each object that moves gets a SetPanel
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->button_rect(0).center());
        for (int i = 0; i < 6; ++i)
            w->poll();
        for (const NodeId id : {a, b, c})
            QCOMPARE(w->session()->snapshot.node(id)->panel->pos[0], 40.0f);
        QCOMPARE(w->session()->snapshot.node(b)->panel->pos[1], 120.0f); // the other axis stays
        // the seventh: distribute vertically; the outer two stay and the gaps are equal
        view->grab();
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->button_rect(7).center());
        for (int i = 0; i < 6; ++i)
            w->poll();
        const auto place = [&](NodeId id) {
            return w->session()->snapshot.node(id)->panel->pos[1];
        };
        QCOMPARE(place(a), 40.0f);
        QCOMPARE(place(c), 200.0f);
        QVERIFY(std::abs((place(b) - (place(a) + 22)) - (place(c) - (place(b) + 22))) <= 1);
        // the bar is for the editor in Arrange: locked, or a viewer, nothing
        w->trigger("view.run_mode"); // lock
        w->panel_view()->grab();
        QVERIFY(!bar->isVisible());
        w->trigger("view.run_mode");
        w->editor()->selection = {a};
        w->panel_view()->refresh();
        QVERIFY(!bar->isVisible()); // one is not a group
    }

    void ctrl_a_and_a_frame_select_on_the_panel_whatever_the_lock_of_the_patch()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        const NodeId a = panel_widget(*w, "slider", 300, 140, 100, 22);
        const NodeId b = panel_widget(*w, "slider", 300, 200, 100, 22);
        w->editor()->add_object("slider", {0, 0}); // in the patch only
        w->poll();
        w->editor()->clear_selection();
        w->trigger("view.run_mode"); // the patch is locked
        QAction *all = w->action("edit.select_all");
        QVERIFY(!all->isEnabled());
        click_pill(*w, ModePill::Part::Panel);
        QVERIFY(!all->isEnabled());  // so is the panel
        w->trigger("view.run_mode"); // arrange
        QVERIFY(all->isEnabled());
        PanelView *view = w->panel_view();
        const std::set<NodeId> both{a, b};
        view->setFocus();
        QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
        QVERIFY(w->editor()->selection == both);
        QVERIFY(view->align_bar()->isVisible());
        // the frame is seen while it is drawn, and the bar comes at the release
        const QPoint from(280, 120), to(420, 240);
        QTest::mousePress(view, Qt::LeftButton, {}, from);
        QVERIFY(w->editor()->selection.empty());
        QTest::mouseMove(view, to);
        const Rgba sel = w->view()->look().selection;
        const QColor edge = view->grab().toImage().pixelColor(350, 120);
        const Rgba bg = w->view()->look().bg;
        QVERIFY(edge != QColor(bg.r, bg.g, bg.b));
        QVERIFY(std::abs(edge.red() - sel.r) < std::abs(bg.r - sel.r) + 1);
        QVERIFY(!view->align_bar()->isVisible());
        QTest::mouseRelease(view, Qt::LeftButton, {}, to);
        QVERIFY(w->editor()->selection == both);
        QVERIFY(view->align_bar()->isVisible());
        // the detached panel, where the menu of the main window does not reach
        w->trigger("view.detach_panel");
        w->editor()->clear_selection();
        QVERIFY(w->panel_canvas()->arrange);
        QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
        QVERIFY(w->editor()->selection == both);
    }

    void view_snap_turns_the_snapping_of_the_patch_and_the_panel_on_and_off()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->action("view.snap")->isChecked());
        QVERIFY(w->view()->canvas().snapping);
        QVERIFY(w->panel_canvas()->snapping);
        w->trigger("view.snap");
        QVERIFY(!w->action("view.snap")->isChecked());
        QVERIFY(!w->view()->canvas().snapping);
        QVERIFY(!w->panel_canvas()->snapping);
        w->trigger("view.snap");
        QVERIFY(w->view()->canvas().snapping);
        QVERIFY(w->panel_canvas()->snapping);
    }

    void a_group_on_the_panel_has_dimensions_and_is_dragged_together_with_guides()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        const Look look = w->view()->look();
        const NodeId a = panel_widget(*w, "slider", 40, 40, 100, 22);
        const NodeId b = panel_widget(*w, "slider", 40, 100, 100, 22);
        const NodeId other = panel_widget(*w, "slider", 300, 250, 100, 22);
        click_pill(*w, ModePill::Part::Panel);
        w->trigger("view.run_mode");
        w->panel_view()->grab();
        PanelView *view = w->panel_view();
        const auto count = [&](const QImage &img, Rgba col) {
            int n = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x)
                    n += img.pixelColor(x, y) == QColor(col.r, col.g, col.b);
            return n;
        };
        // a single widget: its dimensions, in the colour of the selection
        QTest::mouseClick(view, Qt::LeftButton, {}, centre_on_screen(*w, a));
        const auto line_under = [&](const QImage &img, const Rect &r, int below) {
            int n = 0;
            const int y = static_cast<int>(r.bottom()) + below;
            for (int x = static_cast<int>(r.x) + 7; x < static_cast<int>(r.right()) - 7; ++x)
                n += img.pixelColor(x, y) ==
                     QColor(look.selection.r, look.selection.g, look.selection.b);
            return n;
        };
        const Rect ra = w->panel_canvas()->rect_of(*w->session()->snapshot.node(a));
        QVERIFY(line_under(view->grab().toImage(), ra, 16) > static_cast<int>(ra.w) - 20);
        // the widgets that are not selected are not marked at all: around them only the sheet
        const Rect ro = w->panel_canvas()->rect_of(*w->session()->snapshot.node(other));
        const QImage one = view->grab().toImage();
        for (int x = static_cast<int>(ro.x); x < static_cast<int>(ro.right()); ++x) {
            const QColor c = one.pixelColor(x, static_cast<int>(ro.y) - 3);
            QVERIFY(c.lightness() <=
                    QColor(look.border.r, look.border.g, look.border.b).lightness());
        }
        // a group: the dimensions of the whole group and its gaps to the neighbours
        QTest::mouseClick(view, Qt::LeftButton, Qt::ShiftModifier, centre_on_screen(*w, b));
        QVERIFY((w->editor()->selection == std::set<NodeId>{a, b}));
        QVERIFY(w->panel_canvas()->selected_rects().size() == 2);
        QCOMPARE(QString::fromStdString(size_label(bounds_of(w->panel_canvas()->selected_rects()))),
                 QString("100 \u00D7 82"));
        // drag a member: the group goes together and snaps to the edge of the other widget
        // (3 units short of its left edge at x = 300 would be 3z pixels; 1 pixel is within reach)
        const float z = w->panel_canvas()->zoom;
        const QPoint from = centre_on_screen(*w, a);
        QTest::mousePress(view, Qt::LeftButton, {}, from);
        QTest::mouseMove(view, from + QPoint(static_cast<int>(130 * z), 0));
        QTest::mouseMove(view,
                         from + QPoint(static_cast<int>(259.5f * z), 0)); // x = 40 + 259.5 = 299.5
        QVERIFY(!w->panel_canvas()->move_snap().guides.empty());
        QVERIFY(count(view->grab().toImage(), look.guide) > 30); // the solid guide
        QVERIFY(!view->align_bar()->isVisible());                // the bar is out of the way
        QTest::mouseRelease(view, Qt::LeftButton, {},
                            from + QPoint(static_cast<int>(259.5f * z), 0));
        for (int i = 0; i < 6; ++i)
            w->poll();
        QCOMPARE(w->session()->snapshot.node(a)->panel->pos[0], 300.0f);
        QCOMPARE(w->session()->snapshot.node(b)->panel->pos[0], 300.0f);
        QCOMPARE(w->session()->snapshot.node(other)->panel->pos[0], 300.0f);
        QVERIFY(view->align_bar()->isVisible());
        const Rect group = bounds_of({w->panel_canvas()->rect_of(*w->session()->snapshot.node(a)),
                                      w->panel_canvas()->rect_of(*w->session()->snapshot.node(b))});
        const int below = view->align_bar()->y() > static_cast<int>(group.y) ? 50 : 16;
        QVERIFY(line_under(view->grab().toImage(), group, below) > static_cast<int>(group.w) - 20);
        PenSpy spy(view->size()); // nothing dashed: no frame of a group, no frames in Arrange
        view->render(&spy, {}, {}, QWidget::DrawChildren);
        QVERIFY(spy.used() && !spy.dashed());
        // in Present nothing of it
        w->trigger("view.run_mode"); // lock
        w->set_present(true);
        QCOMPARE(count(view->grab().toImage(), look.selection), 0);
        QVERIFY(!view->align_bar()->isVisible());
        w->set_present(false);
    }

    // ------------------------------------------------------------------ the shell (M12-02)

    void there_is_no_menubar_statusbar_toolbar_or_console_dock()
    {
        auto w = window();
        QVERIFY(w->findChild<QMenuBar *>() == nullptr);
        QVERIFY(w->findChild<QStatusBar *>() == nullptr);
        QVERIFY(w->findChild<QToolBar *>() == nullptr);
        // no docks at all (M12-03): the palette, the inspector and the log float over the canvas
        QVERIFY(w->findChildren<QDockWidget *>().isEmpty());
        for (FloatingWindow *f : {w->palette_window(), w->inspector_window(), w->log_window()})
            QCOMPARE(f->parentWidget(), static_cast<QWidget *>(w->shell()));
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
        QCOMPARE(w->mode_pill()->size(),
                 QSize(184, 30)); // + the presets button (owner, 2026-12-07)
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
        // the header, a separator, then File, Edit, View, Presets (X-43), Help
        QStringList titles;
        bool header = false;
        for (QAction *a : w->main_menu()->actions()) {
            if (qobject_cast<QWidgetAction *>(a))
                header = true;
            else if (a->menu())
                titles << a->text();
        }
        QVERIFY(header);
        QCOMPARE(titles, (QStringList{"File", "Edit", "View",
                                      "Help"})); // presets: the button of the switch
        // the items of the old menus are all there, with their shortcuts
        QVERIFY(w->action("file.save")->shortcut() == QKeySequence("Ctrl+S"));
        QVERIFY(w->action("view.run_mode")->shortcut() == QKeySequence("Ctrl+E"));
        w->main_menu()->hide();
        QVERIFY(!w->main_menu()->isVisible());
    }

    void the_host_is_shown_in_the_top_right_corner()
    {
        QCOMPARE(HostMark::host_of("pi.local:7777"), QString("pi.local"));
        QCOMPARE(HostMark::host_of("ws://10.0.0.5:7777/hyd"), QString("10.0.0.5"));
        QCOMPARE(HostMark::host_of("[::1]:7777"), QString("::1"));
        QCOMPARE(HostMark::host_of("bench"), QString("bench"));
        auto w = window();
        w->resize(1000, 700);
        QApplication::processEvents();
        HostMark *mark = w->shell()->host_mark();
        QCOMPARE(mark->host(), QString("loop"));
        QVERIFY(mark->isVisible());
        const QRect r = mark->geometry();
        QVERIFY(r.right() > w->shell()->width() - 30); // at the right edge
        QVERIFY(r.top() < 20);                         // at the top
        QVERIFY(!r.intersects(w->shell()->mode_pill()->geometry()));
        // the inspector opens under it, not over it
        QVERIFY(!w->inspector_window()->geometry().intersects(r));
    }

    void presets_open_like_a_menu_under_their_button_and_ctrl_digits_work()
    {
        auto w = window();
        w->resize(1000, 700);
        QTRY_VERIFY(w->shell()->width() > 600);
        w->activateWindow(); // shortcuts need the active window
        QVERIFY(QTest::qWaitForWindowActive(w.get()));
        QTRY_VERIFY(w->session()->presets.has_value()); // asked by itself
        w->editor()->add_object("toggle", {0, 0});
        w->poll();
        const NodeId t = *w->editor()->selection.begin();
        const auto settle = [&] {
            w->poll();
            hub.flush(engine, hub::Hub::Clock::now() + std::chrono::seconds(2));
            w->poll();
        };
        // the button of the switch opens the window under it
        ModePill *pill = w->mode_pill();
        QTest::mouseClick(pill, Qt::LeftButton, {},
                          pill->part_rect(ModePill::Part::Presets).center());
        PresetsPopup *pop = w->presets_popup();
        QVERIFY(pop && pop->isVisible());
        QVERIFY(pill->presets_open());
        QVERIFY(pop->geometry().top() >= pill->mapToGlobal(QPoint(0, pill->height())).y());
        QVERIFY(pop->row_texts().isEmpty());
        // a name and Store: a new preset, active
        pop->name_field()->setText("warm");
        pop->store_button()->click();
        QTRY_COMPARE(pop->row_texts(), QStringList({"1  warm"}));
        QCOMPARE(w->active_preset(), QString("warm"));
        // a widget moved: the active row says so
        w->session()->widget_input(t, Value::from(true));
        settle();
        QTRY_COMPARE(pop->row_texts(), QStringList({"1  warm •"}));
        // empty name: "preset 2"; the toggle is on in it
        pop->store_button()->click();
        QTRY_COMPARE(pop->row_texts(), QStringList({"1  warm", "2  preset 2"}));
        // a click on a row recalls it: the toggle is off again
        pop->recall_button(0)->click();
        QCOMPARE(w->active_preset(), QString("warm"));
        QTRY_VERIFY((settle(), w->session()->ui_states.at(t) == Value::from(false)));
        // replace: the values now into the row; delete: two clicks
        QVERIFY(pop->replace_button(1) && pop->delete_button(1));
        pop->delete_button(1)->click();
        QTRY_COMPARE(pop->delete_button(1)->text(), QString("delete?"));
        pop->delete_button(1)->click();
        QTRY_COMPARE(pop->row_texts(), QStringList({"1  warm"}));
        // the log says what happened to the presets
        QStringList log;
        for (const auto &l : w->session()->logs)
            log << QString::fromStdString(l.text);
        QVERIFY(log.contains("preset stored: warm"));
        QVERIFY(log.contains("preset recalled: warm"));
        QVERIFY(log.contains("preset deleted: preset 2"));
        // the button again closes it
        pop->hide();
        QVERIFY(!pill->presets_open());
        // Ctrl+Shift+2: a new second preset, Ctrl+1 recalls the first
        w->session()->widget_input(t, Value::from(true));
        settle();
        QTest::keyClick(w.get(), Qt::Key_2, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(*w->session()->presets, (std::vector<std::string>{"warm", "preset 2"}));
        QTest::keyClick(w.get(), Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(w->active_preset(), QString("warm"));
        QTRY_VERIFY((settle(), w->session()->ui_states.at(t) == Value::from(false)));
        QVERIFY(!w->recall_preset_at(9));
        // a viewer: the list, no store, no recall without --viewers-control
        auto v = window(protocol::Role::Viewer);
        QTRY_VERIFY(
            (v->poll(), v->session()->presets.has_value() && !v->session()->presets->empty()));
        v->open_presets();
        QVERIFY(v->presets_popup()->isVisible());
        QTRY_COMPARE(v->presets_popup()->row_texts().size(), 2);
        QVERIFY(!v->presets_popup()->store_button()->isVisibleTo(v->presets_popup()));
        QVERIFY(!v->presets_popup()->recall_button(0)->isEnabled());
        QVERIFY(!v->store_preset_at(1));
        v->presets_popup()->hide();
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            w->open_presets();
            QTest::qWait(50);
            QImage shot = w->grab().toImage();
            QPainter p(&shot);
            p.drawPixmap(w->presets_popup()->pos() - w->mapToGlobal(QPoint(0, 0)),
                         w->presets_popup()->grab());
            p.end();
            shot.save(dir + "/presets-popup.png");
        }
    }

    void present_opens_the_presets_from_the_top_right_corner()
    {
        auto w = window();
        w->resize(1000, 700);
        QTRY_VERIFY(w->shell()->width() > 600);
        w->set_mode(ModePill::Mode::Panel);
        w->set_present(true);
        QWidget *corner = w->shell()->hot_corner();
        QVERIFY(corner->isVisible());
        QVERIFY(corner->geometry().right() >= w->shell()->width() - 1 && corner->y() == 0);
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(corner, &enter);
        QVERIFY(w->presets_popup() && w->presets_popup()->isVisible());
        w->presets_popup()->hide();
        w->set_present(false);
        QVERIFY(!corner->isVisible());
    }

    void lock_is_a_padlock_and_settings_and_disconnect_are_in_the_main_menu()
    {
        auto w = window();
        QCOMPARE(w->action("view.run_mode")->text(), QString("Lock"));
        QAction *settings = w->action("file.settings");
        QAction *disc = w->action("file.disconnect");
        QVERIFY(w->main_menu()->actions().contains(settings));
        QVERIFY(w->main_menu()->actions().contains(disc));
        for (QAction *a : w->main_menu()->actions())
            if (a->menu() && a->text() == "File") {
                QVERIFY(!a->menu()->actions().contains(settings));
                QVERIFY(!a->menu()->actions().contains(disc));
            }
        // the padlock: drawn differently locked and unlocked
        ModePill *pill = w->mode_pill();
        pill->set_run(false);
        const QImage open = pill->grab().toImage();
        pill->set_run(true);
        const QImage closed = pill->grab().toImage();
        const QRect r = pill->part_rect(ModePill::Part::Run);
        QVERIFY(open.copy(r) != closed.copy(r));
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
        // "Patch" is where we are; "Panel" is the other mode of this window (M12-04)
        QVERIFY(w->panel_window() == nullptr);
        QTest::mouseClick(pill, Qt::LeftButton, {},
                          pill->part_rect(ModePill::Part::Patch).center());
        QVERIFY(w->mode() == ModePill::Mode::Patch);
        QTest::mouseClick(pill, Qt::LeftButton, {},
                          pill->part_rect(ModePill::Part::Panel).center());
        QVERIFY(w->mode() == ModePill::Mode::Panel);
        QVERIFY(w->panel_window() == nullptr); // no window of its own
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

    // ------------------------------------------------------------------ floating windows (M12-03)

    /// Drags a floating window by a point of its own (in its coordinates) over `delta` pixels.
    static void drag_by(FloatingWindow *fw, QPoint grab, QPoint delta)
    {
        const QPoint start = fw->mapToGlobal(grab);
        QTest::mousePress(fw, Qt::LeftButton, {}, grab);
        for (int i = 1; i <= 4; ++i)
            QTest::mouseMove(fw, fw->mapFromGlobal(start + delta * i / 4));
        QTest::mouseRelease(fw, Qt::LeftButton, {}, fw->mapFromGlobal(start + delta));
    }
    static void click_part(FloatingWindow *fw, FloatingWindow::Part part)
    {
        QTest::mouseClick(fw, Qt::LeftButton, {}, fw->part_rect(part).center());
    }
    /// A double click on the title bar: folds the window, or unfolds it.
    static void fold(FloatingWindow *fw)
    {
        QTest::mouseDClick(fw, Qt::LeftButton, {},
                           fw->part_rect(FloatingWindow::Part::Title).center());
    }

    void palette_and_inspector_float_where_the_mock_up_puts_them()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *pal = w->palette_window(), *ins = w->inspector_window();
        QVERIFY(pal->isVisible());
        QVERIFY(ins->isVisible());
        QCOMPARE(pal->pos(), QPoint(8, 42));
        QCOMPARE(pal->width(), 198);
        QCOMPARE(ins->width(), 280);
        QCOMPARE(ins->y(), 42); // under the host name, as the palette is under the menu button
        QCOMPARE(ins->x(), w->shell()->width() - 288);
        // the title bar is 24 px; the buttons are 20 x 20, pin - close from the left; there is no
        // fold button (a double click on the title folds)
        QCOMPARE(pal->title_height(), 24);
        const QRect pin = pal->part_rect(FloatingWindow::Part::Pin);
        const QRect close = pal->part_rect(FloatingWindow::Part::Close);
        QCOMPARE(pin.size(), QSize(20, 20));
        QVERIFY(pal->part_rect(FloatingWindow::Part::Collapse).isEmpty());
        QVERIFY(pin.right() < close.left());
        QVERIFY(pal->part_rect(FloatingWindow::Part::Title).right() < pin.left());
        QCOMPARE(close.right() + 1 + 4, pal->width()); // 4 px from the edge
        QCOMPARE(pal->caption(), QString());
        // a palette window is 460 px tall in a window of 700; the inspector shows what is selected
        QCOMPARE(pal->height(), 460);
        // they are part of the main window: a press in one does not reach the canvas
        QVERIFY(w->shell()->childAt(pal->geometry().center()) != w->view());
    }

    void a_window_is_dragged_by_its_title_and_never_leaves_the_main_window()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *pal = w->palette_window();
        QVERIFY(!pal->placed());
        const QPoint grab = pal->part_rect(FloatingWindow::Part::Title).center();
        drag_by(pal, grab, QPoint(100, 60));
        QCOMPARE(pal->pos(), QPoint(108, 102));
        QVERIFY(pal->placed());
        // far to the left and up: held at the edge
        drag_by(pal, pal->part_rect(FloatingWindow::Part::Title).center(), QPoint(-900, -900));
        QCOMPARE(pal->pos(), QPoint(0, 0));
        // far to the right and down: its right and bottom edges stay inside
        drag_by(pal, pal->part_rect(FloatingWindow::Part::Title).center(), QPoint(3000, 3000));
        QCOMPARE(pal->x(), w->shell()->width() - pal->width());
        QCOMPARE(pal->y(), w->shell()->height() - pal->height());
        // the layout is kept in the settings (and in editor.json when they are persisted)
        const auto &l = w->settings().layout.at("palette");
        QVERIFY(l.placed);
        QCOMPARE(l.x, pal->x());
        QCOMPARE(l.h, pal->height());
        // a window made smaller keeps its windows inside it
        w->resize(500, 400);
        QTRY_VERIFY(w->shell()->width() < 520);
        for (FloatingWindow *f : {w->palette_window(), w->inspector_window()}) {
            QVERIFY2(QRect(QPoint(0, 0), w->shell()->size()).contains(f->geometry()),
                     qPrintable(f->id()));
        }
    }

    void the_corner_resizes_a_window_down_to_a_minimum()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *pal = w->palette_window();
        const QPoint corner = pal->part_rect(FloatingWindow::Part::Resize).center();
        drag_by(pal, corner, QPoint(60, 40));
        QCOMPARE(pal->size(), QSize(198 + 60, 460 + 40));
        QCOMPARE(pal->pos(), QPoint(8, 42)); // the top left corner stays
        drag_by(pal, pal->part_rect(FloatingWindow::Part::Resize).center(), QPoint(-900, -900));
        QCOMPARE(pal->size(), QSize(160, 120)); // the minimum of the palette
        QVERIFY(pal->placed());
    }

    void a_window_folds_to_its_title_closes_and_comes_back_from_view()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *pal = w->palette_window();
        QVERIFY(!pal->collapsed());
        fold(pal);
        QVERIFY(pal->collapsed());
        QCOMPARE(pal->height(), 24 + 2); // the title bar and the frame
        QVERIFY(!pal->content()->isVisible());
        QVERIFY(w->settings().layout.at("palette").collapsed);
        fold(pal);
        QVERIFY(!pal->collapsed());
        QCOMPARE(pal->height(), 460);
        QVERIFY(pal->content()->isVisible());
        // close: the window goes, View → Palette brings it back
        QVERIFY(w->action("view.palette")->isChecked());
        click_part(pal, FloatingWindow::Part::Close);
        QVERIFY(!pal->isVisible());
        QVERIFY(!pal->shown());
        QVERIFY(!w->action("view.palette")->isChecked());
        w->trigger("view.palette");
        QVERIFY(pal->isVisible());
        QVERIFY(w->action("view.palette")->isChecked());
        // the same for the inspector
        click_part(w->inspector_window(), FloatingWindow::Part::Close);
        QVERIFY(!w->inspector_window()->isVisible());
        w->trigger("view.inspector");
        QVERIFY(w->inspector_window()->isVisible());
    }

    void a_click_raises_a_window_and_a_pinned_one_stays_over_the_others()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *pal = w->palette_window(), *ins = w->inspector_window();
        const auto above = [&](QWidget *a, QWidget *b) {
            const auto kids = w->shell()->children();
            return kids.indexOf(a) > kids.indexOf(b);
        };
        // the one clicked last is on top
        QTest::mouseClick(pal, Qt::LeftButton, {}, QPoint(30, 100));
        QVERIFY(above(pal, ins));
        QTest::mouseClick(ins, Qt::LeftButton, {},
                          ins->part_rect(FloatingWindow::Part::Title).center());
        QVERIFY(above(ins, pal));
        // pinned: held over the other floating windows
        click_part(pal, FloatingWindow::Part::Pin);
        QVERIFY(pal->pinned());
        QVERIFY(above(pal, ins));
        QTest::mouseClick(ins, Qt::LeftButton, {},
                          ins->part_rect(FloatingWindow::Part::Title).center());
        QVERIFY(above(pal, ins));
        // and the menu button, the switch and the crumbs lie over every window
        QVERIFY(above(w->menu_button(), pal));
        QVERIFY(above(w->mode_pill(), ins));
        click_part(pal, FloatingWindow::Part::Pin);
        QVERIFY(!pal->pinned());
        QVERIFY(w->settings().layout.at("palette").pinned == false);
    }

    void reset_layout_puts_every_window_back_and_forgets_the_layout()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *pal = w->palette_window();
        drag_by(pal, pal->part_rect(FloatingWindow::Part::Title).center(), QPoint(200, 100));
        click_part(pal, FloatingWindow::Part::Pin);
        click_part(w->inspector_window(), FloatingWindow::Part::Close);
        w->trigger("view.log_window");
        QVERIFY(w->log_window()->isVisible());
        QVERIFY(!w->settings().layout.empty());
        w->trigger("view.reset_layout");
        QVERIFY(w->settings().layout.empty());
        QCOMPARE(pal->pos(), QPoint(8, 42));
        QVERIFY(!pal->placed());
        QVERIFY(!pal->pinned());
        QVERIFY(w->inspector_window()->isVisible()); // open by default
        QVERIFY(!w->log_window()->isVisible());      // and the log is closed by default
    }

    void a_saved_layout_is_restored_and_follows_the_window_when_it_was_never_moved()
    {
        Settings s;
        s.layout["palette"] = WindowLayout{true, 120, 90, 210, 300, true, true, true};
        s.layout["log"] = WindowLayout{true, 300, 200, 400, 250, true, false, false};
        s.layout["inspector"] = WindowLayout{}; // never moved
        MainWindow w(s, false);
        w.show();
        w.attach(
            std::make_unique<LoopbackTransport>(hub, engine, ++next_id, protocol::Role::Editor),
            "loop");
        w.poll();
        QTRY_VERIFY(w.shell()->width() > 600);
        FloatingWindow *pal = w.palette_window();
        QCOMPARE(pal->pos(), QPoint(120, 90));
        QCOMPARE(pal->width(), 210);
        QVERIFY(pal->collapsed());
        QCOMPARE(pal->height(), 24 + 2);
        QVERIFY(pal->pinned());
        QVERIFY(w.log_window()->shown());
        QVERIFY(w.log_window()->isVisible());
        QCOMPARE(w.log_window()->geometry(), QRect(300, 200, 400, 250));
        // an inspector never moved keeps to the right edge as the window grows
        FloatingWindow *ins = w.inspector_window();
        QCOMPARE(ins->x(), w.shell()->width() - 288);
        w.resize(w.width() + 100, w.height());
        QTRY_COMPARE(ins->x(), w.shell()->width() - 288);
    }

    void a_saved_place_survives_a_window_that_starts_smaller_and_the_window_is_remembered()
    {
        Settings s;
        s.layout["palette"] = WindowLayout{true, 700, 60, 200, 300, true, false, false};
        auto w = std::make_unique<MainWindow>(s, false);
        w->resize(500, 400); // the window starts smaller than where the palette was put
        w->show();
        w->attach(
            std::make_unique<LoopbackTransport>(hub, engine, ++next_id, protocol::Role::Editor),
            "loop");
        w->poll();
        FloatingWindow *pal = w->palette_window();
        QTRY_VERIFY(w->shell()->width() > 0 && w->shell()->width() < 600);
        QVERIFY(pal->x() + pal->width() <= w->shell()->width()); // squeezed in for now
        w->trigger("view.log_window"); // the layout is saved meanwhile: the place is kept
        w->trigger("view.log_window");
        QCOMPARE(w->settings().layout.at("palette").x, 700);
        w->resize(1200, 700);
        QTRY_COMPARE(pal->x(), 700); // room again: where the user put it
        // the main window: its size goes to the settings when it closes, and comes back
        w->resize(760, 520); // within the screen of the tests
        QTRY_COMPARE(w->size(), QSize(760, 520));
        w->close();
        const Settings saved = w->settings();
        QVERIFY(!saved.window.empty());
        MainWindow again(saved, false);
        QCOMPARE(again.size(), QSize(760, 520));
    }

    void a_value_sent_to_an_argument_inlet_goes_into_the_box_text()
    {
        auto w = window();
        w->editor()->add_object("metro 100", {0, 0});
        w->poll();
        InspectorView *in = w->inspector();
        QVERIFY(in != nullptr && in->send_field(1) != nullptr);
        in->send_field(1)->setText("250"); // the interval inlet
        QTest::keyClick(in->send_field(1), Qt::Key_Return);
        w->poll();
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].text),
                 QString("metro 250"));
        in = w->inspector();
        in->send_field(0)->setText("stop"); // the on/off inlet stands for no argument
        QTest::keyClick(in->send_field(0), Qt::Key_Return);
        w->poll();
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].text),
                 QString("metro 250"));
    }

    // Settings: a folder of the engine's machine, chosen in its own file dialog
    void the_file_dialog_chooses_a_folder()
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "hy-folder-dialog-test";
        fs::remove_all(dir);
        fs::create_directories(dir / "libs");
        std::ofstream(dir / "notes.txt") << "x";
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{hub::HubConfig{dir, "t", false}, e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        const QString top = QString::fromStdString(fs::weakly_canonical(dir).string());
        const auto ready = [&](FileDialog &d) {
            for (int i = 0; i < 4; ++i) {
                s.poll();
                d.refresh();
            }
        };
        FileDialog dlg(s, false);
        dlg.choose_folder(QStringLiteral("Add a library folder"));
        ready(dlg);
        QVERIFY(dlg.choosing_folder());
        QCOMPARE(dlg.windowTitle(), QString("Add a library folder"));
        QCOMPARE(dlg.ok_button()->text(), QString("Choose"));
        QVERIFY(!dlg.preview()->isVisibleTo(&dlg));
        QVERIFY(!dlg.filter()->isVisibleTo(&dlg));
        QTreeWidget *f = dlg.files();
        QCOMPARE(f->topLevelItemCount(), 2); // the files are shown, for the eyes
        QCOMPARE(f->topLevelItem(1)->text(0), QString("notes.txt"));
        dlg.activate(f->topLevelItem(1)); // but a file is not taken
        QVERIFY(dlg.accepted_path().isEmpty());
        // the selected folder is taken, by its absolute path
        f->setCurrentItem(f->topLevelItem(0));
        QCOMPARE(dlg.name_edit()->text(), QString("libs"));
        dlg.accept_name();
        QCOMPARE(dlg.result(), int(QDialog::Accepted));
        QCOMPARE(dlg.accepted_path(), top + "/libs");
        // nothing selected: the folder that is open
        FileDialog here(s, false);
        here.choose_folder(QStringLiteral("Choose the Python venv"));
        ready(here);
        here.files()->clearSelection();
        here.accept_name();
        QCOMPARE(here.accepted_path(), top);
        fs::remove_all(dir);
    }

    // X-35: the library folders and the venv are chosen in the engine's file dialog
    void the_settings_dialog_sets_the_engines_library_folders()
    {
        auto saved = std::make_shared<protocol::EngineSettings>();
        hub::HubConfig c{std::filesystem::temp_directory_path(), "t", false};
        const auto get = [saved] {
            protocol::res::EngineSettings r;
            r.settings = *saved;
            r.file = "/tmp/hyd.json";
            r.restart = !saved->lib_dirs.empty();
            return r;
        };
        c.settings = hub::HubConfig::Settings{
            get,
            [saved, get](const protocol::EngineSettings &st)
                -> std::expected<protocol::res::EngineSettings, std::string> {
                *saved = st;
                return get();
            }};
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{std::move(c), e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        SettingsDialog dlg(Settings{}, &s, QString());
        QStringList asked;
        dlg.set_browse_folder([&](const QString &title, const QString &) {
            asked << title;
            return title.contains("venv") ? QStringLiteral("/home/u/venv")
                                          : QStringLiteral("/opt/hy-libs");
        });
        for (int i = 0; i < 5; ++i) {
            s.poll();
            dlg.refresh();
        }
        QVERIFY(dlg.libs_list()->isEnabled());
        QVERIFY(dlg.lib_add_button()->isEnabled());
        QVERIFY(!dlg.lib_remove_button()->isEnabled()); // nothing selected
        QVERIFY(!dlg.engine_dirty());
        dlg.lib_add_button()->click();
        dlg.lib_add_button()->click(); // the same folder twice: once
        QCOMPARE(dlg.lib_dirs(), QStringList{"/opt/hy-libs"});
        dlg.venv_browse_button()->click();
        QCOMPARE(dlg.venv_edit()->text(), QString("/home/u/venv"));
        QCOMPARE(asked.size(), 3);
        QVERIFY(dlg.engine_dirty());
        QVERIFY(dlg.engine_button()->isEnabled());
        dlg.send_engine();
        for (int i = 0; i < 5; ++i) {
            s.poll();
            dlg.refresh();
        }
        QCOMPARE(saved->lib_dirs, std::vector<std::string>{"/opt/hy-libs"});
        QCOMPARE(saved->python_venv, std::string("/home/u/venv"));
        QVERIFY(!dlg.engine_dirty());
        // removed again (the engine's answer filled the list anew: nothing is selected)
        QVERIFY(!dlg.lib_remove_button()->isEnabled());
        dlg.libs_list()->setCurrentRow(0);
        QVERIFY(dlg.lib_remove_button()->isEnabled());
        dlg.lib_remove_button()->click();
        QVERIFY(dlg.lib_dirs().isEmpty());
        QVERIFY(dlg.engine_dirty());
    }

    void the_settings_dialog_edits_the_editor_and_asks_the_engine()
    {
        auto w = window();
        SettingsDialog dlg(w->settings(), w->session(), QString());
        QCOMPARE(dlg.theme_box()->currentText(), QString("Dark"));
        QVERIFY(!dlg.venv_edit()->isEnabled()); // until the engine answers
        // this engine keeps no settings: it says so
        for (int i = 0; i < 5; ++i) {
            w->poll();
            dlg.refresh();
        }
        QVERIFY(w->session()->engine_settings_error.has_value());
        QVERIFY(!dlg.engine_button()->isEnabled());
        dlg.theme_box()->setCurrentText("Light");
        dlg.scale_box()->setCurrentIndex(dlg.scale_box()->findData(125));
        dlg.name_edit()->setText("bench");
        const Settings s = dlg.settings();
        QCOMPARE(s.theme, std::string("Light"));
        QCOMPARE(s.scale, 1.25);
        w->apply_settings(s);
        QCOMPARE(w->settings().theme, std::string("Light"));
        QCOMPARE(w->settings().name, std::string("bench"));
        QVERIFY(w->lsp() != nullptr);
        QVERIFY(w->action("file.settings")->isEnabled());
        w->apply_settings(Settings{}); // back, for the other tests
    }

    void the_layout_goes_to_editor_json_when_the_settings_are_persisted()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
        {
            MainWindow w(Settings{}, true);
            w.show();
            w.attach(
                std::make_unique<LoopbackTransport>(hub, engine, ++next_id, protocol::Role::Editor),
                "loop");
            w.poll();
            QTRY_VERIFY(w.shell()->width() > 600);
            FloatingWindow *pal = w.palette_window();
            drag_by(pal, pal->part_rect(FloatingWindow::Part::Title).center(), QPoint(50, 50));
        }
        const Settings back = Settings::load(Settings::default_path());
        QVERIFY(back.layout.contains("palette"));
        QVERIFY(back.layout.at("palette").placed);
        QCOMPARE(back.layout.at("palette").x, 58);
        // the keys of the Rust editor keep their places: the layout comes after them
        QFile f(QString::fromStdString(Settings::default_path().string()));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        QVERIFY(text.indexOf("\"scale\"") < text.indexOf("\"layout\""));
        qunsetenv("XDG_CONFIG_HOME");
    }

    // The scene of N1 / O1 for the gallery: the patch of the mock-up with its crossing wires and
    // the knob selected (M13-01).
    void gallery_of_the_drawing()
    {
        const QString dir = qEnvironmentVariable("HY_SCREENSHOTS");
        if (dir.isEmpty())
            QSKIP("set HY_SCREENSHOTS to write the picture");
        auto w = window();
        w->resize(1280, 760);
        QTRY_VERIFY(w->shell()->width() > 600);
        const auto add = [&](const char *text, float x, float y) {
            w->editor()->add_object(text, {x, y});
            w->poll();
            return *w->editor()->selection.begin();
        };
        const NodeId metro = add("metro 250", 220, 90), knob = add("knob @label hi", 520, 80),
                     counter = add("counter 0 16", 250, 170), random = add("random 0 1", 380, 170),
                     scale = add("scale 0 15 200 800", 220, 260),
                     print = add("print cnt", 410, 260), chart = add("chart 2", 290, 360);
        const auto wire = [&](NodeId a, std::uint16_t out, NodeId b, std::uint16_t in) {
            w->editor()->connect(PortRef{a, out}, PortRef{b, in});
            w->poll();
        };
        wire(metro, 0, counter, 0);
        wire(metro, 0, random, 0);
        wire(knob, 0, random, 2);
        wire(counter, 0, scale, 0);
        wire(counter, 0, print, 0);
        wire(random, 0, scale, 4);
        wire(scale, 0, chart, 1);
        wire(random, 0, chart, 0);
        w->editor()->selection = {knob};
        for (const char *theme : {"Dark", "Light"}) {
            w->trigger(QStringLiteral("view.theme.%1").arg(theme));
            w->poll();
            QTest::qWait(100);
            const QString t = QString(theme).toLower();
            w->grab().save(dir + "/n1-" + t + ".png");
            w->editor()->selection = {counter, random};
            w->poll();
            QTest::qWait(50);
            w->grab().save(dir + "/n5-" + t + ".png");
            w->editor()->selection = {knob};
        }
    }

    // M13-02, M13-03: windows are tables and the small widgets are trays: rules on top and at the
    // bottom, no side lines, no shadow in either theme
    void windows_and_trays_have_rules_but_no_sides_and_no_shadow()
    {
        for (const bool light : {true, false}) {
            Settings s;
            s.theme = light ? "Light" : "Dark";
            MainWindow w(s, false);
            w.resize(900, 600);
            w.show();
            w.attach(
                std::make_unique<LoopbackTransport>(hub, engine, ++next_id, protocol::Role::Editor),
                "loop");
            w.poll();
            QTRY_VERIFY(w.shell()->width() > 600);
            w.inspector_window()->set_shown(false);
            const QImage img = w.shell()->grab().toImage();
            const Look look = w.view()->look();
            const auto is = [&](int x, int y, Rgba c) {
                return img.pixelColor(x, y) == QColor(c.r, c.g, c.b);
            };
            for (const QWidget *part : {static_cast<const QWidget *>(w.palette_window()),
                                        static_cast<const QWidget *>(w.menu_button()),
                                        static_cast<const QWidget *>(w.mode_pill())}) {
                const QRect r = part->geometry();
                const int x = r.left() + r.width() / 2;
                QVERIFY2(is(x, r.top(), look.rule), part->metaObject()->className());
                QVERIFY2(is(x, r.top() + 1, look.rule), part->metaObject()->className());
                QVERIFY2(is(x, r.bottom(), look.rule), part->metaObject()->className());
                // the left column is the fill of the window
                QVERIFY2(is(r.left(), r.top() + 4, look.panel), part->metaObject()->className());
            }
            // under the palette: the canvas and its grid, nothing darker
            const QRect r = w.palette_window()->geometry();
            const QColor grid(look.grid_major.r, look.grid_major.g, look.grid_major.b);
            const QColor bg(look.bg.r, look.bg.g, look.bg.b);
            for (int x = r.left() + 10; x < r.right() - 10; ++x)
                QVERIFY(img.pixelColor(x, r.bottom() + 4).lightness() >=
                        std::min(bg.lightness(), grid.lightness()));
        }
    }

    // ------------------------------------------------------------------ the palette (M12-03)

    void the_palette_folds_all_groups_but_ui_and_shows_counts()
    {
        auto w = window();
        PaletteView *pal = w->palette();
        QTRY_VERIFY(pal->item("metro") != nullptr);
        QCOMPARE(pal->categories().front(), QString("ui"));
        QVERIFY(!pal->collapsed("ui"));
        for (const QString &c : pal->categories())
            if (c != "ui")
                QVERIFY2(pal->collapsed(c), qPrintable(c));
        QVERIFY(pal->count("ui") >= 18);
        QVERIFY(pal->count("flow") > 0);
        // the widgets are a grid of 44 px cells with 24 px icons
        auto *grid = pal->item("slider")->listWidget();
        QCOMPARE(grid->gridSize(), QSize(44, 44));
        QCOMPARE(grid->iconSize(), QSize(24, 24));
        QCOMPARE(grid->viewMode(), QListView::IconMode);
        // a click on the header unfolds a group, another folds it again
        QWidget *head = pal->header("math");
        QVERIFY(head != nullptr);
        QCOMPARE(head->height(), 22);
        QTest::mouseClick(head, Qt::LeftButton);
        QVERIFY(!pal->collapsed("math"));
        QVERIFY(pal->item("scale")->listWidget()->isVisibleTo(pal));
        QTest::mouseClick(pal->header("math"), Qt::LeftButton);
        QVERIFY(pal->collapsed("math"));
        // no key hints in the palette: nothing says "Ctrl+" and the entries carry no shortcuts
        for (QLabel *l : pal->findChildren<QLabel *>())
            QVERIFY(!l->text().contains("Ctrl"));
        QVERIFY(pal->search_field()->placeholderText() == "search objects");
        QCOMPARE(pal->search_field()->height(), 24);
    }

    void a_query_replaces_the_groups_with_ranked_hits_and_widens_the_window()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        PaletteView *pal = w->palette();
        FloatingWindow *win = w->palette_window();
        QTRY_VERIFY(pal->item("scale") != nullptr);
        QCOMPARE(win->width(), 198);
        QVERIFY(pal->results() == nullptr);
        pal->search_field()->setText("sc");
        QVERIFY(pal->results() != nullptr);
        QCOMPARE(win->width(), 240); // wider for the descriptions
        QVERIFY(pal->categories().isEmpty());
        QVERIFY(pal->results()->count() >= 2);
        // the ranking of 06 §8 did not change: names that start with the word come first
        QCOMPARE(pal->visible_types().front().left(2), QString("sc"));
        // a row: the name, the category, and a description (kept in the item)
        QListWidgetItem *first = pal->results()->item(0);
        QCOMPARE(first->data(Qt::UserRole).toString(), pal->visible_types().front());
        QVERIFY(!first->data(Qt::UserRole + 1).toString().isEmpty());
        QVERIFY(!first->data(Qt::UserRole + 2).toString().isEmpty());
        QCOMPARE(pal->current_result(), 0);
        // Down moves the current row, Enter adds that one
        QTest::keyClick(pal->search_field(), Qt::Key_Down);
        QCOMPARE(pal->current_result(), 1);
        const QString second = pal->visible_types().at(1);
        QTest::keyClick(pal->search_field(), Qt::Key_Return);
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});
        QCOMPARE(QString::fromStdString(w->session()->snapshot.nodes[0].text), second);
        QTest::keyClick(pal->search_field(), Qt::Key_Up);
        QCOMPARE(pal->current_result(), 0);
        // clearing the query brings the groups and the width back
        pal->search_field()->setText("");
        QVERIFY(pal->results() == nullptr);
        QCOMPARE(win->width(), 198);
        QCOMPARE(pal->categories().front(), QString("ui"));
        // a window the user made wider is not narrowed by a search
        win->place(QRect(win->pos(), QSize(300, win->height())));
        pal->search_field()->setText("sc");
        QCOMPARE(win->width(), 300);
        pal->search_field()->setText("");
        QCOMPARE(win->width(), 300);
    }

    // ------------------------------------------------------------------ the inspector (M12-03)

    void the_inspector_says_what_it_shows_and_folds_itself_without_a_selection()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        FloatingWindow *win = w->inspector_window();
        w->poll();
        QVERIFY(win->folded());     // nothing selected: only the title
        QVERIFY(!win->collapsed()); // folded by the program, not by the user: not saved so
        const auto saved_fold = [&w] {
            const auto it = w->settings().layout.find("inspector");
            return it != w->settings().layout.end() && it->second.collapsed;
        };
        QVERIFY(!saved_fold());
        QCOMPARE(win->caption(), QString("no node selected"));
        QCOMPARE(win->height(), 24 + 2);
        w->editor()->add_object("+ 1", {0, 0});
        w->poll();
        QVERIFY(!win->folded());
        QCOMPARE(win->caption(), QString("+")); // the name of the node, no number
        QCOMPARE(win->width(), 280);
        // several nodes: how many
        w->editor()->add_object("print", {0, 100});
        w->poll();
        w->editor()->select_all();
        w->poll();
        QCOMPARE(win->caption(), QString("2 nodes"));
        QVERIFY(w->inspector()->findChildren<QLabel *>().size() >= 3);
        // the selection goes: the window folds again, and unfolds with the next one
        w->editor()->clear_selection();
        w->poll();
        QVERIFY(win->folded());
        QVERIFY(w->inspector()->summary() != nullptr); // the document is what it shows
        fold(win); // nothing to unfold: the double click does nothing
        QVERIFY(win->folded() && !win->collapsed());
        w->editor()->select_all();
        w->poll();
        QVERIFY(!win->folded());
        // a window the user folded stays so, whatever is selected, and is saved so
        fold(win);
        QVERIFY(win->collapsed());
        QVERIFY(saved_fold());
        w->editor()->clear_selection();
        w->poll();
        w->editor()->select_all();
        w->poll();
        QVERIFY(win->folded() && win->collapsed());
        fold(win);
        QVERIFY(!win->folded());
    }

    void the_inspector_has_sections_rows_of_24_px_and_values_in_the_colour_of_their_type()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->editor()->add_object("metro 100", {0, 0});
        w->poll();
        InspectorView *in = w->inspector();
        QStringList sections;
        for (QLabel *l : in->findChildren<QLabel *>("section"))
            sections << l->text();
        QVERIFY(sections.contains("TEXT"));
        QVERIFY(sections.contains("INLETS"));
        QVERIFY(sections.contains("OUTLETS"));
        QCOMPARE(in->text_edit()->height(), 24);
        QCOMPARE(in->send_field(0)->height(), 24);
        QCOMPARE(in->send_field(0)->placeholderText(), QString("send"));
        // the live value is in the colour of the type of its outlet
        const Look look = w->view()->look();
        const auto values = in->findChildren<QLabel *>("value");
        QVERIFY(!values.isEmpty());
        const auto *outlet = &w->session()->snapshot.nodes[0].ports.outlets[0];
        const Rgba col = look.port(outlet->ty);
        QVERIFY2(values.front()->styleSheet().contains(QString("#%1%2%3")
                                                           .arg(col.r, 2, 16, QLatin1Char('0'))
                                                           .arg(col.g, 2, 16, QLatin1Char('0'))
                                                           .arg(col.b, 2, 16, QLatin1Char('0'))),
                 qPrintable(values.front()->styleSheet()));
        QCOMPARE(values.front()->height(), 24);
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
        // System: the desktop's scheme, and it follows a change (owner, 2026-12-04)
        QStyleHints *hints = QGuiApplication::styleHints();
        hints->setColorScheme(Qt::ColorScheme::Light);
        if (hints->colorScheme() != Qt::ColorScheme::Light)
            QSKIP("the platform does not take a colour scheme");
        w->trigger("view.theme.System");
        QVERIFY(w->view()->look().bg.r > dark.r);
        hints->setColorScheme(Qt::ColorScheme::Dark);
        QTRY_COMPARE(w->view()->look().bg.r, dark.r);
        hints->unsetColorScheme();
        w->trigger("view.theme.Dark");
    }

    // X-48: the file dialog shows this computer's files too, of the kind it is asked for
    void the_file_dialog_switches_to_this_computer()
    {
        QTemporaryDir here;
        QVERIFY(here.isValid());
        std::ofstream((here.path() + "/x.csv").toStdString()) << "a,b\n1,2\n";
        std::ofstream((here.path() + "/y.txt").toStdString()) << "text";
        QDir(here.path()).mkdir("sub");
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{hub::HubConfig{std::filesystem::temp_directory_path(), "t", false}, e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        FileDialog dlg(s, false);
        dlg.set_kind(QStringLiteral("CSV (*.csv)"), QStringLiteral(".csv"));
        QVERIFY(!dlg.local_tab()->isVisibleTo(&dlg)); // only when asked for
        dlg.allow_local(true);
        QVERIFY(dlg.local_tab()->isVisibleTo(&dlg) && dlg.local_tab()->isChecked());
        QVERIFY(dlg.local());
        QCOMPARE(dlg.directory(), QDir::homePath());
        QCOMPARE(dlg.system_list()->item(0)->data(Qt::UserRole).toString(), QDir::homePath());
        QVERIFY(!dlg.bookmarks_list()->parentWidget()->isVisibleTo(&dlg)); // the engine's
        dlg.go_to(here.path());
        QTreeWidget *f = dlg.files();
        QCOMPARE(f->topLevelItemCount(), 2); // the folder and the CSV: the filter is the kind's
        QCOMPARE(f->topLevelItem(0)->text(0), QString("sub"));
        QCOMPARE(f->topLevelItem(1)->text(0), QString("x.csv"));
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            auto w = window(); // the style of the application, as the editor has it
            dlg.set_look(Look::dark());
            dlg.grab().save(dir + "/file-dialog-local.png");
        }
        dlg.filter()->setCurrentIndex(0);
        QCOMPARE(f->topLevelItemCount(), 3);
        dlg.activate(f->topLevelItem(2)); // not a CSV: not taken
        QVERIFY(dlg.accepted_path().isEmpty());
        dlg.activate(f->topLevelItem(1));
        QVERIFY(dlg.accepted_local());
        QCOMPARE(dlg.accepted_path(), here.path() + "/x.csv");
        // back to the engine's machine: its working folder
        FileDialog e(s, true);
        e.set_kind(QStringLiteral("CSV (*.csv)"), QStringLiteral(".csv"));
        e.allow_local(false);
        for (int i = 0; i < 4; ++i) {
            s.poll();
            e.refresh();
        }
        QVERIFY(!e.local());
        QVERIFY(e.engine_tab()->isChecked());
        e.name_edit()->setText("out"); // saved as a CSV
        e.accept_name();
        QVERIFY(!e.accepted_local());
        QVERIFY2(e.accepted_path().endsWith("/out.csv"), qPrintable(e.accepted_path()));
    }

    // owner, 2026-12-09: the palette and the inspector hold the keyboard only in a field
    void the_patch_keeps_the_focus_outside_the_fields()
    {
        auto w = window();
        QTRY_VERIFY(w->shell()->width() > 600);
        w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(w.get()));
        PaletteView *pal = w->palette();
        QListWidget *list = pal->findChild<QListWidget *>();
        QVERIFY(list);
        list->setFocus();
        QTRY_VERIFY(w->view()->hasFocus()); // a list: back to the patch
        pal->search_field()->setFocus();
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        QVERIFY(pal->search_field()->hasFocus()); // a field keeps it
        w->view()->setFocus();
        QTRY_VERIFY(w->view()->hasFocus());
    }

    // owner, 2026-12-09: every file dialog opens in the last folder of its side and lists the
    // recent ones, this computer's too
    void every_file_dialog_opens_in_the_last_folder()
    {
        QTemporaryDir here, there;
        QVERIFY(here.isValid() && there.isValid());
        QDir(here.path()).mkdir("a");
        QDir(here.path()).mkdir("b");
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{hub::HubConfig{there.path().toStdString(), "t", false}, e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        std::vector<std::string> recent{there.path().toStdString()};
        std::vector<std::string> local{(here.path() + "/gone").toStdString(),
                                       (here.path() + "/a").toStdString()};
        std::vector<std::string> marks;
        int saved = 0;
        const FileHistory *before = file_history();
        FileHistory h{&recent, &local, &marks, [&] { ++saved; }};
        set_file_history(&h);
        {
            FileDialog dlg(s, false);
            dlg.set_kind(QStringLiteral("CSV (*.csv)"), QStringLiteral(".csv"));
            dlg.allow_local(true);
            prepare_dialog(dlg);
            QCOMPARE(dlg.directory(), here.path() + "/a"); // the first that is there
            QVERIFY(dlg.recent_list()->parentWidget()->isVisibleTo(&dlg));
            QCOMPARE(dlg.recent_list()->count(), 2);
            QCOMPARE(dlg.recent_list()->item(1)->data(Qt::UserRole).toString(), here.path() + "/a");
            dlg.set_local(false); // the engine's side: its last folder, its recent ones
            QCOMPARE(dlg.directory(), there.path());
            QCOMPARE(dlg.recent_list()->count(), 1);
            dlg.set_local(true);
            dlg.go_to(here.path() + "/b");
            remember_dialog(dlg, true);
        }
        QCOMPARE(local.front(), (here.path() + "/b").toStdString());
        QCOMPARE(recent.size(), std::size_t{1}); // the other side's list as it was
        QCOMPARE(saved, 1);
        {
            FileDialog dlg(s, true); // the next one starts there
            dlg.allow_local(true);
            prepare_dialog(dlg);
            QCOMPARE(dlg.directory(), here.path() + "/b");
            remember_dialog(dlg, false); // Cancel: nothing new
        }
        QCOMPARE(saved, 1);
        set_file_history(before);
    }

    // owner, 2026-12-09: a save dialog makes a folder, on either machine, and goes into it
    void the_save_dialog_makes_a_folder()
    {
        QTemporaryDir here, there;
        QVERIFY(here.isValid() && there.isValid());
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{hub::HubConfig{there.path().toStdString(), "t", false}, e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        FileDialog open(s, false);
        QVERIFY(!open.new_dir_button()->isVisibleTo(&open)); // opening makes no folder
        FileDialog dlg(s, true);
        QVERIFY(dlg.new_dir_button()->isVisibleTo(&dlg));
        QVERIFY(!dlg.new_dir_edit()->isVisibleTo(&dlg));
        dlg.new_dir_button()->click();
        QVERIFY(dlg.new_dir_edit()->isVisibleTo(&dlg));
        // this computer
        dlg.allow_local(true);
        dlg.go_to(here.path());
        dlg.make_dir(QStringLiteral("a/b")); // not a name
        QVERIFY(!QFileInfo::exists(here.path() + "/a"));
        dlg.make_dir(QStringLiteral("  made "));
        QVERIFY(QFileInfo(here.path() + "/made").isDir());
        QCOMPARE(dlg.directory(), here.path() + "/made");
        QVERIFY(!dlg.new_dir_edit()->isVisibleTo(&dlg));
        dlg.make_dir(QStringLiteral("inner"));
        QVERIFY(QFileInfo(here.path() + "/made/inner").isDir());
        // the engine's machine: the answer comes through refresh()
        dlg.set_local(false);
        dlg.go_to(there.path());
        dlg.make_dir(QStringLiteral("remote"));
        for (int i = 0; i < 6 && dlg.directory() != there.path() + "/remote"; ++i) {
            s.poll();
            dlg.refresh();
        }
        QVERIFY(QFileInfo(there.path() + "/remote").isDir());
        QCOMPARE(dlg.directory(), there.path() + "/remote");
        // there already: it stays where it is
        dlg.go_to(there.path());
        dlg.make_dir(QStringLiteral("remote"));
        for (int i = 0; i < 6; ++i) {
            s.poll();
            dlg.refresh();
        }
        QCOMPARE(dlg.directory(), there.path());
        QVERIFY(dlg.new_dir_edit()->toolTip().contains("there already"));
    }

    // X-48: files go between this computer and the engine's machine, both ways
    void the_copy_dialog_copies_files_both_ways()
    {
        QTemporaryDir here, there;
        QVERIFY(here.isValid() && there.isValid());
        std::ofstream((here.path() + "/up.csv").toStdString(), std::ios::binary) << "1,2\n";
        std::ofstream((there.path() + "/down.bin").toStdString(), std::ios::binary)
            << std::string("\0\1\xff", 3);
        Engine e2{nodes_std::make_registry(), ClockMode::Virtual};
        hub::Hub h2{hub::HubConfig{there.path().toStdString(), "t", false}, e2};
        LoopbackTransport t(h2, e2, 1, protocol::Role::Editor);
        client::Session s(t, "x");
        s.poll();
        // the session's own calls
        auto got = read_engine_file(s, there.path() + "/down.bin");
        QVERIFY(got.has_value());
        QCOMPARE(got->size(), std::size_t{3});
        QVERIFY(!read_engine_file(s, there.path() + "/none").has_value());
        QVERIFY(write_engine_file(s, there.path() + "/w.txt", {'o', 'k'}, false).has_value());
        const auto again = write_engine_file(s, there.path() + "/w.txt", {'x'}, false);
        QVERIFY(!again && again.error().startsWith("exists:"));

        FileCopyDialog dlg(s, Look::dark());
        dlg.go_local(here.path());
        dlg.go_engine(there.path());
        for (int i = 0; i < 4; ++i) {
            s.poll();
            dlg.refresh();
        }
        QCOMPARE(dlg.engine_list()->topLevelItemCount(), 2); // down.bin, w.txt
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            auto w = window();
            dlg.grab().save(dir + "/copy-files.png");
        }
        QCOMPARE(dlg.copy_to_engine(), 0); // nothing selected
        QVERIFY(dlg.status()->text().contains("Select"));
        dlg.local_list()->topLevelItem(0)->setSelected(true);
        QCOMPARE(dlg.copy_to_engine(), 1);
        QVERIFY(QFile::exists(there.path() + "/up.csv"));
        for (int i = 0; i < 4; ++i) {
            s.poll();
            dlg.refresh();
        }
        QCOMPARE(dlg.engine_list()->topLevelItemCount(), 3);
        for (int i = 0; i < dlg.engine_list()->topLevelItemCount(); ++i)
            dlg.engine_list()->topLevelItem(i)->setSelected(
                dlg.engine_list()->topLevelItem(i)->text(0) == "down.bin");
        QCOMPARE(dlg.copy_to_local(), 1);
        QFile copied(here.path() + "/down.bin");
        QVERIFY(copied.open(QIODevice::ReadOnly));
        QCOMPARE(copied.readAll(), QByteArray("\0\1\xff", 3));
    }

    // X-48: the file chosen for a `csv.read` node is read at once and its box keeps the path
    void a_csv_node_takes_the_chosen_file()
    {
        QTemporaryDir there;
        QVERIFY(there.isValid());
        const QString path = there.path() + "/t.csv";
        std::ofstream(path.toStdString(), std::ios::binary) << "a,b\n1,2\n3,4\n";
        auto w = window();
        w->editor()->add_object("csv.read @as dict", {40, 40});
        w->poll();
        const protocol::NodeView n = w->session()->snapshot.nodes[0];
        set_csv_file(*w->session(), n, path);
        const auto read = [&] {
            w->poll();
            return w->session()->snapshot.nodes[0].status == std::optional<std::string>("2 × 2");
        };
        QTRY_VERIFY(read());
        const protocol::NodeView &after = w->session()->snapshot.nodes[0];
        QCOMPARE(after.id, n.id); // not made again
        QVERIFY2(QString::fromStdString(after.text).startsWith("csv.read \"" + path + "\""),
                 after.text.c_str());
        QVERIFY(QString::fromStdString(after.text).contains("@as dict"));
        QVERIFY(!after.error);
        // the inspector has the file's buttons; Read again reads what the file has now
        w->inspector()->refresh();
        QVERIFY(w->inspector()->choose_file_button() != nullptr);
        QVERIFY(w->inspector()->read_again_button() != nullptr);
        // beside the path field, in its row
        QVERIFY(w->inspector()->arg_field(0) != nullptr);
        QCOMPARE(w->inspector()->choose_file_button()->parentWidget(),
                 w->inspector()->arg_field(0)->parentWidget());
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            w->inspector()->resize(320, 420);
            w->inspector()->grab().save(dir + "/csv-inspector.png");
        }
        std::ofstream(path.toStdString(), std::ios::binary) << "a,b\n1,2\n3,4\n5,6\n";
        QTest::mouseClick(w->inspector()->read_again_button(), Qt::LeftButton);
        const auto three = [&] {
            w->poll();
            return w->session()->snapshot.nodes[0].status == std::optional<std::string>("3 × 2");
        };
        QTRY_VERIFY(three());
    }

    void a_csv_write_node_takes_the_chosen_file_and_writes_there()
    {
        QTemporaryDir there;
        QVERIFY(there.isValid());
        const QString path = there.path() + "/log.csv";
        auto w = window();
        w->editor()->add_object("csv.write @header t,v", {40, 40});
        w->poll();
        const protocol::NodeView n = w->session()->snapshot.nodes[0];
        set_csv_file(*w->session(), n, path);
        w->poll();
        QTRY_VERIFY((w->poll(), QString::fromStdString(w->session()->snapshot.nodes[0].text)
                                    .startsWith("csv.write \"" + path + "\"")));
        QCOMPARE(w->session()->snapshot.nodes[0].id, n.id); // not made again
        w->session()->req(protocol::req::SendValue{
            PortRef{n.id, 0}, Value::list({Value::from(1), Value::from(2.5)})});
        w->poll();
        std::ifstream in(path.toStdString(), std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        QCOMPARE(QString::fromStdString(text), QStringLiteral("t,v\n1,2.5\n"));
        // the inspector: the file's button beside the path, no "read again"
        w->inspector()->refresh();
        QVERIFY(w->inspector()->choose_file_button() != nullptr);
        QVERIFY(w->inspector()->read_again_button()->isHidden());
    }

    // Alt+X: the command line at the bottom runs a menu command by name (owner, 2026-12-08)
    void the_command_line_runs_menu_commands()
    {
        auto w = window();
        w->resize(1280, 760);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        CommandLine *line = w->command_line();
        QVERIFY(line != nullptr && !line->isVisible()); // only when called
        QTest::keyClick(w.get(), Qt::Key_X, Qt::AltModifier);
        QTRY_VERIFY(line->isVisible());
        QCOMPARE(line->geometry().bottom(), line->parentWidget()->height() - 1); // at the bottom
        QVERIFY(line->list()->count() > 10); // every enabled command
        QTest::keyClicks(line->edit(), "snap");
        QCOMPARE(line->list()->currentItem()->data(Qt::UserRole).toString(),
                 QStringLiteral("view.snap"));
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            line->edit()->clear();
            QTest::keyClicks(line->edit(), "s");
            w->grab().save(dir + "/command-line.png");
            line->edit()->clear();
            QTest::keyClicks(line->edit(), "snap");
        }
        const bool snapping = w->view()->canvas().snapping;
        QTest::keyClick(line->edit(), Qt::Key_Return);
        QVERIFY(!line->isVisible());
        QCOMPARE(w->view()->canvas().snapping, !snapping);
        // words narrow, in any order; Esc closes without running
        QTest::keyClick(w.get(), Qt::Key_X, Qt::AltModifier);
        QTRY_VERIFY(line->isVisible());
        QTest::keyClicks(line->edit(), "theme-d");
        QCOMPARE(line->list()->count(), 1);
        QCOMPARE(line->list()->currentItem()->data(Qt::UserRole).toString(),
                 QStringLiteral("view.theme.Dark"));
        // the names of the commands: the id without its menu
        QCOMPARE(command_name("file.copy_files"), std::string("copy-files"));
        QCOMPARE(command_name("view.scale.150"), std::string("scale-150"));
        QCOMPARE(command_name("view.run_mode"), std::string("lock"));
        const auto first = [&](const char *typed) {
            line->edit()->clear();
            QTest::keyClicks(line->edit(), typed);
            return line->list()->currentItem()->data(Qt::UserRole + 1).toString();
        };
        QCOMPARE(first("open"), QStringLiteral("open"));      // the exact name before open-sub
        QCOMPARE(first("c-f"), QStringLiteral("copy-files")); // the beginnings of its words
        QCOMPARE(first("save-a"), QStringLiteral("save-as"));
        QTest::keyClick(line->edit(), Qt::Key_Tab); // the name into the line
        QCOMPARE(line->edit()->text(), QStringLiteral("save-as"));
        QTest::keyClick(line->edit(), Qt::Key_Escape);
        QVERIFY(!line->isVisible());
        // nothing matches: Enter keeps the line
        QTest::keyClick(w.get(), Qt::Key_X, Qt::AltModifier);
        QTRY_VERIFY(line->isVisible());
        QTest::keyClicks(line->edit(), "zzzz");
        QCOMPARE(line->list()->count(), 0);
        QTest::keyClick(line->edit(), Qt::Key_Return);
        QVERIFY(line->isVisible());
        QTest::keyClick(line->edit(), Qt::Key_G, Qt::ControlModifier);
        QVERIFY(!line->isVisible());
    }

    void a_patch_opens_for_reference_and_pastes_through_the_system_clipboard()
    {
        auto w = window();
        const QString path = QStringLiteral(HY_SOURCE_DIR "/examples/hello.hyp");
        w->open_reference_file(path);
        ReferenceWindow *ref = nullptr;
        for (int i = 0; i < 50 && !ref; ++i) {
            w->poll();
            const auto found = w->findChildren<ReferenceWindow *>();
            ref = found.isEmpty() ? nullptr : found.first();
        }
        QVERIFY(ref != nullptr);
        QVERIFY(ref->isWindow());
        QVERIFY(ref->windowTitle().contains(QStringLiteral("for reference")));
        client::Session &rs = ref->session();
        QVERIFY(!rs.can_edit());
        QVERIFY(!rs.snapshot.nodes.empty());
        // nothing runs there and nothing changes there
        ref->editor().select_all();
        QVERIFY(!ref->editor().delete_selection());
        // copy all of it: onto the system clipboard
        QGuiApplication::clipboard()->clear();
        QVERIFY(ref->editor().copy());
        ref->poll();
        QVERIFY(system_clipboard_patch().has_value());
        // and Paste in the main window takes it
        const std::size_t before = w->session()->snapshot.nodes.size();
        w->trigger(QStringLiteral("edit.paste"));
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), before + rs.snapshot.nodes.size());
        // a copy in the main window goes there too
        w->editor()->select_all();
        QVERIFY(w->editor()->copy());
        w->poll();
        const auto text = system_clipboard_patch();
        QVERIFY(text.has_value());
        QCOMPARE(Patch::from_json_str(*text)->graph.nodes().size(),
                 w->session()->snapshot.nodes.size());
        ref->close();
    }

    void f1_opens_an_example_of_the_selected_node()
    {
        auto w = window();
        w->editor()->selection.clear();
        w->trigger(QStringLiteral("help.node")); // nothing selected: nothing opens
        QVERIFY(w->findChildren<ReferenceWindow *>().isEmpty());
        QCOMPARE(w->action("help.node")->shortcut(), QKeySequence(Qt::Key_F1));

        const auto help = node_help(NodeDoc("metro", "time", ""));
        QVERIFY(help.has_value());
        QGuiApplication::clipboard()->setText(QString::fromStdString(*help->to_json_string()));
        w->trigger(QStringLiteral("edit.paste"));
        w->poll();
        const auto &nodes = w->session()->snapshot.nodes;
        QVERIFY(!nodes.empty());
        w->editor()->select_only(nodes.front().id);
        w->poll();
        w->trigger(QStringLiteral("help.node"));
        const auto found = w->findChildren<ReferenceWindow *>();
        QCOMPARE(found.size(), 1);
        QVERIFY(found.first()->windowTitle().startsWith(QStringLiteral("Help: ")));
        QVERIFY(!found.first()->session().can_edit());
        found.first()->close();
    }

    void every_node_type_has_help()
    {
        const auto in = [](const auto &self, const Graph &g, std::string_view type) -> bool {
            return std::ranges::any_of(
                g.nodes(), [&](const auto &n) { // inlet, outlet: inside a `p`
                    return n.second.ty == type || (n.second.sub && self(self, *n.second.sub, type));
                });
        };
        const auto has = [&](const Patch &p, std::string_view type) {
            return in(in, p.graph, type);
        };
        Registry r;
        nodes_std::register_all(r);
        for (const NodeDoc *d : r.docs()) {
            const auto p = node_help(*d);
            QVERIFY2(p.has_value(), d->name.c_str());
            QVERIFY2(has(*p, d->name), d->name.c_str());
            QVERIFY2(has(*p, "note"), d->name.c_str()); // what it does, in words
        }
        // written by hand (more than the generated source, node and print)
        QVERIFY(node_help(r.get("route")->doc())->graph.size() > 6);
        // a type the editor was not built with: the note says what the engine knows
        const auto own = node_help(NodeDoc("mylib/filter", "mine", "Filters."));
        QVERIFY(own.has_value() && has(*own, "mylib/filter") && has(*own, "note"));
    }
};

QTEST_MAIN(MainWindowTest)
#include "main_window_test.moc"
