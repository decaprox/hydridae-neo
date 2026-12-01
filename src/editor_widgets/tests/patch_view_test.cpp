// PatchView offscreen: real Qt events in, the engine's state out, and the painted pixels.
#include <filesystem>

#include <QApplication>
#include <QtTest/QtTest>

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
        r.view.set_theme(Theme::Paper);
        const QImage paper = r.view.grab().toImage();
        QVERIFY(paper.pixelColor(51, 51).lightness() > 200);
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
        // the selected node has an accent frame: look at a pixel of its top edge
        const Rect box = node_rect(n, r.ed.view);
        const QImage img = r.view.grab().toImage();
        const Rgba acc = r.view.look().accent;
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
