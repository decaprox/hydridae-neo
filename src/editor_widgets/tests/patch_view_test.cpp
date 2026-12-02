// PatchView offscreen: real Qt events in, the engine's state out, and the painted pixels.
#include <filesystem>

#include <QApplication>
#include <QtTest/QtTest>

#include "hy/editor_widgets/align_bar.hpp"
#include "hy/editor_widgets/patch_view.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::editor_widgets;
using namespace hy::client::testing;

class PatchViewTest : public QObject
{
    Q_OBJECT

    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};

    struct Rig
    {
        LoopbackTransport t;
        client::Session s;
        Editor ed;
        PatchView view;
        Rig(PatchViewTest &o, protocol::Role role)
            : t(o.hub, o.engine, 1, role)
            , s(t, "loop")
            , ed(s)
            , view(ed)
        {
            view.resize(640, 480);
            view.show();
            s.poll();
            s.req(protocol::req::New{}); // the document is shared by the tests: start empty
            s.poll();
            view.refresh();
        }
        void pump()
        {
            s.poll();
            view.refresh();
        }
    };

    static QPoint pt(Vec2 v) { return QPoint(static_cast<int>(v.x), static_cast<int>(v.y)); }

private Q_SLOTS:
    void paints_the_theme_background_and_a_grid()
    {
        Rig r(*this, protocol::Role::Editor);
        const QImage img = r.view.grab().toImage();
        QCOMPARE(img.size(), QSize(640, 480));
        const Rgba bg = r.view.look().bg;
        // a point between grid lines is the plain background
        QCOMPARE(img.pixelColor(51, 51), QColor(bg.r, bg.g, bg.b));
        // the grid line through the origin (40, 40) differs from it
        QVERIFY(img.pixelColor(40, 100) != QColor(bg.r, bg.g, bg.b));
        r.view.set_theme(Theme::Light);
        const QImage paper = r.view.grab().toImage();
        QVERIFY(paper.pixelColor(51, 51).lightness() > 200);
    }

    void the_box_editor_completes_names_and_hints_attributes()
    {
        Rig r(*this, protocol::Role::Editor);
        QTest::mouseDClick(&r.view, Qt::LeftButton, {}, QPoint(200, 150));
        QLineEdit *box = r.view.box_editor();
        QVERIFY(box != nullptr);
        QTest::keyClicks(box, "metr");
        QVERIFY(r.view.box_suggestions()->isVisible());
        QVERIFY(r.view.box_suggestions()->count() >= 1);
        QVERIFY(r.view.box_suggestions()->item(0)->text().startsWith("metro"));
        QTest::keyClick(box, Qt::Key_Tab); // accepts the first and adds a space
        QCOMPARE(box->text(), QString("metro "));
        QVERIFY(r.view.box_signature()->isVisible());
        QVERIFY(r.view.box_signature()->text().startsWith("metro"));
        // a slider hints its attributes, and `@` completes them
        box->setText("slider 0 @m");
        QVERIFY(r.view.box_signature()->text().contains("@min"));
        QVERIFY(r.view.box_suggestions()->isVisible());
        QCOMPARE(r.view.box_suggestions()->count(), 2); // @min @max
        QTest::keyClick(box, Qt::Key_Down);             // pick @max
        QTest::keyClick(box, Qt::Key_Down);
        QTest::keyClick(box, Qt::Key_Return); // accepts the pick instead of creating
        QCOMPARE(box->text(), QString("slider 0 @max "));
        QVERIFY(r.view.box_editor() != nullptr);
        QTest::keyClick(box, Qt::Key_Escape); // cancels
        QVERIFY(r.view.box_editor() == nullptr);
        QVERIFY(!r.view.box_suggestions()->isVisible());
        r.pump();
        QCOMPARE(r.s.snapshot.nodes.size(), std::size_t{0});
    }

    void a_note_is_edited_in_place_as_markdown()
    {
        Rig r(*this, protocol::Role::Editor);
        r.ed.add_object("note @text \"# Hello\\n\\nsome text\"", {0, 0});
        r.pump();
        QCOMPARE(r.s.snapshot.nodes.size(), std::size_t{1});
        const auto &n = r.s.snapshot.nodes[0];
        QVERIFY(n.widget && *n.widget == "note");
        const Rect box = node_rect(n, r.ed.view);
        QTest::mouseDClick(
            &r.view, Qt::LeftButton, {},
            QPoint(static_cast<int>(box.x + box.w / 2), static_cast<int>(box.y + box.h / 2)));
        NoteEditor *ed = r.view.note_editor();
        QVERIFY(ed != nullptr);
        QVERIFY(r.view.box_editor() == nullptr); // not the line editor
        // it shows the rendered text: a heading, not "# Hello"
        QVERIFY(ed->toPlainText().startsWith("Hello"));
        QVERIFY(!ed->toPlainText().contains('#'));
        // what is typed: a new heading by "## " and a list by "- ", bold by Ctrl+B
        ed->moveCursor(QTextCursor::End);
        QTest::keyClick(ed, Qt::Key_Return); // a line break, not the end
        QVERIFY(r.view.note_editor() != nullptr);
        QTest::keyClicks(ed, "## Second");
        QTest::keyClick(ed, Qt::Key_Return);
        QTest::keyClicks(ed, "- one");
        QTest::keyClick(ed, Qt::Key_Return); // inside a list: the next item
        QVERIFY(r.view.note_editor() != nullptr);
        QTest::keyClicks(ed, "two");
        const QString md = ed->markdown();
        QVERIFY2(md.startsWith("# Hello"), qPrintable(md));
        QVERIFY2(md.contains("## Second"), qPrintable(md));
        QVERIFY2(md.contains("- one"), qPrintable(md));
        QVERIFY2(md.contains("- two"), qPrintable(md));
        QTest::keyClick(ed, Qt::Key_Return); // still a line break: the editor stays open
        QVERIFY(r.view.note_editor() != nullptr);
        QTest::keyClick(ed, Qt::Key_Return, Qt::ControlModifier); // Ctrl+Enter ends it
        QVERIFY(r.view.note_editor() == nullptr);
        r.pump();
        const Value *t = nullptr;
        if (const auto it = r.s.snapshot.nodes[0].attrs.find("text");
            it != r.s.snapshot.nodes[0].attrs.end())
            t = &it->second;
        QVERIFY(t && t->get_if<StringPtr>());
        QVERIFY(QString::fromStdString(**t->get_if<StringPtr>()).contains("## Second"));
    }

    void ports_catch_from_a_distance_show_a_cursor_and_a_tooltip()
    {
        Rig r(*this, protocol::Role::Editor);
        r.ed.add_object("metro 100", {0, 0});
        r.pump();
        const auto &n = r.s.snapshot.nodes[0];
        const Rect box = node_rect(n, r.ed.view);
        const Vec2 out = outlet_pos(box, 0, n.ports.outlets.size(), r.ed.view.zoom);
        const QPointF near(out.x + 6, out.y + 6); // beside and below the mark
        const auto move = [&](QPointF p) {
            QMouseEvent e(QEvent::MouseMove, p, r.view.mapToGlobal(p), Qt::NoButton, Qt::NoButton,
                          Qt::NoModifier);
            QApplication::sendEvent(&r.view, &e);
        };
        move(near);
        QCOMPARE(r.view.cursor().shape(), Qt::CrossCursor);
        move(QPointF(400, 400));
        QCOMPARE(r.view.cursor().shape(), Qt::ArrowCursor);
        QVERIFY(r.view.tooltip_at(near).startsWith("outlet 0"));
        const Vec2 in = inlet_pos(box, 0, n.ports.inlets.size(), r.ed.view.zoom);
        QVERIFY(r.view.tooltip_at(QPointF(in.x, in.y - 5)).contains("inlet 0"));
        // over the body: what the node is
        QVERIFY(
            r.view.tooltip_at(QPointF(box.x + box.w / 2, box.y + box.h / 2)).startsWith("metro"));
        QVERIFY(r.view.tooltip_at(QPointF(500, 400)).isEmpty());
    }

    void double_click_creates_a_box_and_it_is_drawn()
    {
        Rig r(*this, protocol::Role::Editor);
        QTest::mouseDClick(&r.view, Qt::LeftButton, {}, QPoint(200, 150));
        QVERIFY(r.view.box_editor() != nullptr);
        QTest::keyClicks(r.view.box_editor(), "metro 100");
        QTest::keyClick(r.view.box_editor(), Qt::Key_Return);
        r.pump();
        QCOMPARE(r.s.snapshot.nodes.size(), std::size_t{1});
        QVERIFY(r.view.box_editor() == nullptr);
        const auto &n = r.s.snapshot.nodes[0];
        QCOMPARE(QString::fromStdString(n.text), QString("metro 100"));
        QCOMPARE(n.pos, (std::array<float, 2>{160, 110}));
        // the selected node has a frame in the selection colour: look at a pixel of its top edge
        const Rect box = node_rect(n, r.ed.view);
        const QImage img = r.view.grab().toImage();
        const Rgba acc = r.view.look().selection;
        const QColor c =
            img.pixelColor(static_cast<int>(box.x + box.w / 2) + 3, static_cast<int>(box.y));
        QVERIFY2(std::abs(c.red() - acc.r) < 40 && std::abs(c.blue() - acc.b) < 40,
                 qPrintable(c.name()));
    }

    void dragging_between_ports_connects_and_draws_the_line()
    {
        Rig r(*this, protocol::Role::Editor);
        r.ed.add_object("metro 100", {0, 0});
        r.pump();
        r.ed.add_object("print", {0, 120});
        r.pump();
        const auto &nodes = r.s.snapshot.nodes;
        const Rect ra = node_rect(nodes[0], r.ed.view);
        const Rect rb = node_rect(nodes[1], r.ed.view);
        const QPoint out = pt(outlet_pos(ra, 0, 1, 1.0f));
        const QPoint in = pt(inlet_pos(rb, 0, 1, 1.0f));
        QTest::mousePress(&r.view, Qt::LeftButton, {}, out);
        QTest::mouseMove(&r.view, QPoint(out.x(), out.y() + 30));
        QTest::mouseMove(&r.view, in + QPoint(1, 1));
        QTest::mouseRelease(&r.view, Qt::LeftButton, {}, in + QPoint(1, 1));
        r.pump();
        QCOMPARE(r.s.snapshot.connections.size(), std::size_t{1});
        // the vertical line of the connection runs between the boxes, in the colour of its type
        const QImage img = r.view.grab().toImage();
        const Rgba col = r.view.look().port(PortType::Bang);
        bool found = false;
        for (int dx = -3; dx <= 3 && !found; ++dx) {
            const QColor c = img.pixelColor(out.x() + dx, (out.y() + in.y()) / 2);
            found = std::abs(c.red() - col.r) < 30 && std::abs(c.green() - col.g) < 30 &&
                    std::abs(c.blue() - col.b) < 30;
        }
        QVERIFY(found);
    }

    void a_wire_is_a_solid_line_whatever_its_type()
    {
        // M12-01: there is no dashed wire; the type is told by colour alone
        Rig r(*this, protocol::Role::Editor);
        r.ed.add_object("metro 100", {0, 0});
        r.pump();
        r.ed.add_object("print", {0, 160});
        r.pump();
        const auto &nodes = r.s.snapshot.nodes;
        const Rect ra = node_rect(nodes[0], r.ed.view);
        const Rect rb = node_rect(nodes[1], r.ed.view);
        const QPoint out = pt(outlet_pos(ra, 0, 1, 1.0f));
        const QPoint in = pt(inlet_pos(rb, 0, 1, 1.0f));
        QTest::mousePress(&r.view, Qt::LeftButton, {}, out);
        QTest::mouseMove(&r.view, QPoint(out.x(), out.y() + 30));
        QTest::mouseMove(&r.view, in + QPoint(1, 1));
        QTest::mouseRelease(&r.view, Qt::LeftButton, {}, in + QPoint(1, 1));
        r.pump();
        QCOMPARE(r.s.snapshot.connections.size(), std::size_t{1});
        r.view.set_theme(Theme::Dark);
        const QImage img = r.view.grab().toImage();
        const Rgba col = r.view.look().port(PortType::Bang);
        // every pixel row of the run between the two boxes (not the arrow head) has the wire
        int rows = 0;
        for (int y = out.y() + 2; y < in.y() - 12; ++y, ++rows) {
            bool found = false;
            for (int dx = -3; dx <= 3 && !found; ++dx) {
                const QColor c = img.pixelColor(out.x() + dx, y);
                found = std::abs(c.red() - col.r) < 30 && std::abs(c.green() - col.g) < 30 &&
                        std::abs(c.blue() - col.b) < 30;
            }
            QVERIFY2(found, qPrintable(QStringLiteral("a gap in the wire at y=%1").arg(y)));
        }
        QVERIFY(rows > 40);
    }

    // ------------------------------------------------------------------ alignment (M12-06)

    static NodeId add_at(Rig &r, const char *text, float x, float y)
    {
        r.ed.add_object(text, {x, y});
        r.pump();
        return *r.ed.selection.begin();
    }

    void the_alignment_bar_stands_over_two_or_more_nodes_and_aligns_them()
    {
        Rig r(*this, protocol::Role::Editor);
        const NodeId a = add_at(r, "toggle", 100, 120);
        const NodeId b = add_at(r, "toggle", 220, 160);
        const NodeId c = add_at(r, "toggle", 340, 200);
        AlignBar *bar = r.view.align_bar();
        // one node, no bar
        r.ed.selection = {a};
        r.pump();
        QVERIFY(!bar->isVisible());
        // two: the bar, 200 x 28, over the group, centred on it; distribution waits for a third
        r.ed.selection = {a, b};
        r.pump();
        QVERIFY(bar->isVisible());
        QCOMPARE(bar->size(), QSize(200, 28));
        const Rect ra = node_rect(*r.s.snapshot.node(a), r.ed.view);
        const Rect rb = node_rect(*r.s.snapshot.node(b), r.ed.view);
        const float top = std::min(ra.y, rb.y), left = std::min(ra.x, rb.x),
                    right = std::max(ra.right(), rb.right());
        QCOMPARE(bar->y(), static_cast<int>(top) - 28 - 8);
        QVERIFY(std::abs(bar->x() + 100 - static_cast<int>((left + right) / 2)) <= 1);
        QVERIFY(!bar->distribute_enabled());
        // three: distribution is there
        r.ed.selection = {a, b, c};
        r.pump();
        QVERIFY(bar->distribute_enabled());
        // eight buttons: three, a line, three, a line, two
        QVERIFY(bar->button_rect(2).right() < bar->button_rect(3).left());
        QVERIFY(bar->button_rect(5).right() < bar->button_rect(6).left());
        // the first button aligns left: the three have one x; one request, one step of undo
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->button_rect(0).center());
        r.pump();
        r.pump();
        for (const NodeId id : {a, b, c})
            QCOMPARE(r.s.snapshot.node(id)->pos[0], 100.0f);
        QCOMPARE(r.s.snapshot.node(b)->pos[1], 160.0f);
        r.ed.undo();
        r.pump();
        r.pump();
        QCOMPARE(r.s.snapshot.node(b)->pos[0], 220.0f);
        QCOMPARE(r.s.snapshot.node(c)->pos[0], 340.0f);
        // the sixth button aligns the bottoms, the seventh distributes horizontally
        r.ed.selection = {a, b, c};
        r.pump();
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->button_rect(5).center());
        r.pump();
        r.pump();
        const float bottom =
            r.s.snapshot.node(a)->pos[1] + node_rect(*r.s.snapshot.node(a), View{{0, 0}, 1}).h;
        for (const NodeId id : {b, c})
            QVERIFY(std::abs(r.s.snapshot.node(id)->pos[1] +
                             node_rect(*r.s.snapshot.node(id), View{{0, 0}, 1}).h - bottom) <= 1);
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->button_rect(6).center());
        r.pump();
        r.pump();
        const auto wa = node_rect(*r.s.snapshot.node(a), View{{0, 0}, 1});
        const auto wb = node_rect(*r.s.snapshot.node(b), View{{0, 0}, 1});
        const auto wc = node_rect(*r.s.snapshot.node(c), View{{0, 0}, 1});
        QVERIFY(std::abs((wb.x - wa.right()) - (wc.x - wb.right())) <= 1);
        // run mode (locked) and a viewer have no bar
        r.ed.toggle_run_mode();
        r.pump();
        QVERIFY(!bar->isVisible());
        r.ed.toggle_run_mode();
        Rig v(*this, protocol::Role::Viewer);
        v.ed.selection = {};
        v.pump();
        QVERIFY(!v.view.align_bar()->isVisible());
    }

    void the_bar_goes_under_the_group_when_there_is_no_room_above()
    {
        Rig r(*this, protocol::Role::Editor);
        const NodeId a = add_at(r, "toggle", 100, -20); // the top of the view: the screen y is 20
        const NodeId b = add_at(r, "toggle", 220, -10);
        r.ed.selection = {a, b};
        r.pump();
        AlignBar *bar = r.view.align_bar();
        QVERIFY(bar->isVisible());
        const Rect ra = node_rect(*r.s.snapshot.node(a), r.ed.view);
        const Rect rb = node_rect(*r.s.snapshot.node(b), r.ed.view);
        QCOMPARE(bar->y(), static_cast<int>(std::max(ra.bottom(), rb.bottom())) + 8);
        // while the nodes are dragged the bar is out of the way
        const QPoint from(static_cast<int>(ra.x + ra.w / 2), static_cast<int>(ra.y + ra.h / 2));
        QTest::mousePress(&r.view, Qt::LeftButton, {}, from);
        QTest::mouseMove(&r.view, from + QPoint(30, 40));
        QVERIFY(!bar->isVisible());
        QTest::mouseRelease(&r.view, Qt::LeftButton, {}, from + QPoint(30, 40));
        r.pump();
        QVERIFY(bar->isVisible());
    }

    void guides_gaps_and_the_size_chip_are_drawn_and_leave_with_the_gesture()
    {
        Rig r(*this, protocol::Role::Editor);
        const Look look = r.view.look();
        const NodeId fixed = add_at(r, "toggle", 200, 150);
        const NodeId moving = add_at(r, "toggle", 400, 250);
        r.ed.selection = {moving};
        r.pump();
        const auto count = [&](const QImage &img, Rgba col) {
            int n = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x)
                    n += img.pixelColor(x, y) == QColor(col.r, col.g, col.b);
            return n;
        };
        // a single widget carries a chip with its size, in the colour of the selection
        const int chip_before = count(r.view.grab().toImage(), look.selection);
        QVERIFY2(chip_before > 100, qPrintable(QString::number(chip_before)));
        // drag it 203 px to the left: its left edge is 3 px from the left edge of `fixed`; it snaps
        // and a dashed guide in the colour `guide` runs through both
        const Rect rm = node_rect(*r.s.snapshot.node(moving), r.ed.view);
        const QPoint from(static_cast<int>(rm.x + rm.w / 2), static_cast<int>(rm.y + rm.h / 2));
        QTest::mousePress(&r.view, Qt::LeftButton, {}, from);
        QTest::mouseMove(&r.view, from + QPoint(-100, 0));
        QTest::mouseMove(&r.view, from + QPoint(-203, 0));
        QVERIFY(!r.view.canvas().move_snap().guides.empty());
        const QImage during = r.view.grab().toImage();
        QVERIFY2(count(during, look.guide) > 30,
                 qPrintable(QString::number(count(during, look.guide))));
        // ... and the gap between them is labelled, on a plate of the canvas colour
        QVERIFY(!r.view.canvas().move_snap().gaps.empty());
        QTest::mouseRelease(&r.view, Qt::LeftButton, {}, from + QPoint(-203, 0));
        r.pump();
        QCOMPARE(r.s.snapshot.node(moving)->pos[0], 200.0f);
        // the gesture is over: the guides are gone
        QVERIFY(count(r.view.grab().toImage(), look.guide) <
                10); // a stray anti-aliased pixel at most
        // a group of two: a dashed frame and gaps to the neighbours, the chip says "w × h"
        r.ed.selection = {fixed, moving};
        r.pump();
        const QImage group = r.view.grab().toImage();
        QVERIFY(count(group, look.selection) > 100);
        QVERIFY(r.view.align_bar()->isVisible());
    }

    void paint_speed_on_500_nodes()
    {
        Rig r(*this, protocol::Role::Editor);
        // a grid of 500 boxes with a connection from each to the next in its row
        for (int i = 0; i < 500; ++i)
            r.ed.add_object(i % 2 ? "print" : "metro 100",
                            {static_cast<float>((i % 25) * 90), static_cast<float>((i / 25) * 60)});
        r.pump();
        QCOMPARE(r.s.snapshot.nodes.size(), std::size_t{500});
        for (int i = 0; i + 1 < 500; i += 2)
            r.ed.connect(PortRef{r.s.snapshot.nodes[static_cast<std::size_t>(i)].id, 0},
                         PortRef{r.s.snapshot.nodes[static_cast<std::size_t>(i + 1)].id, 0});
        r.pump();
        r.view.resize(1200, 900);
        QImage img(1200, 900, QImage::Format_ARGB32_Premultiplied);
        QElapsedTimer t;
        t.start();
        constexpr int frames = 20;
        for (int i = 0; i < frames; ++i)
            r.view.render(&img);
        const double fps = frames * 1000.0 / static_cast<double>(t.elapsed());
        qInfo("patch view: %.1f frames/s on 500 nodes (ASan/UBSan debug build)", fps);
        // the target of 06 §16 (60 fps) is for the release build; here only a floor
        QVERIFY2(fps > 3.0, qPrintable(QString::number(fps)));
    }

    void keys_wheel_and_the_viewer()
    {
        Rig r(*this, protocol::Role::Editor);
        r.ed.add_object("bang", {10, 10});
        r.pump();
        QVERIFY(!r.ed.selection.empty());
        QTest::keyClick(&r.view, Qt::Key_Delete);
        r.pump();
        QVERIFY(r.s.snapshot.nodes.empty());
        QTest::keyClick(&r.view, Qt::Key_Z, Qt::ControlModifier);
        r.pump();
        QCOMPARE(r.s.snapshot.nodes.size(), std::size_t{1});
        // Ctrl+E locks; the label says so
        QTest::keyClick(&r.view, Qt::Key_E, Qt::ControlModifier);
        QVERIFY(r.ed.run_mode);
        QVERIFY(!r.view.grab().toImage().isNull());
        QTest::keyClick(&r.view, Qt::Key_E, Qt::ControlModifier);
        QVERIFY(!r.ed.run_mode);
        // the wheel zooms with Ctrl
        const float z = r.ed.view.zoom;
        QWheelEvent w(QPointF(100, 100), QPointF(100, 100), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::ControlModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&r.view, &w);
        QVERIFY(r.ed.view.zoom != z);
    }
};

QTEST_MAIN(PatchViewTest)
#include "patch_view_test.moc"
