// Every widget kind painted with a state: not blank, and the state shows in the pixels.
#include <QImage>
#include <QPainter>
#include <QtTest/QtTest>

#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/icons.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::editor_widgets;

namespace {

protocol::NodeView widget(const char *kind, Attrs attrs = {}, std::vector<Value> args = {})
{
    protocol::NodeView n;
    n.id = NodeId{1};
    n.ty = kind;
    n.widget = kind;
    n.attrs = std::move(attrs);
    n.args = std::move(args);
    return n;
}

QImage paint(const protocol::NodeView &n, const Value *state, QSizeF size = {160, 100})
{
    QImage img(static_cast<int>(size.width()) + 20, static_cast<int>(size.height()) + 20,
               QImage::Format_ARGB32);
    const Look look = Look::graphite();
    img.fill(QColor(look.bg.r, look.bg.g, look.bg.b));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, false);
    draw_widget(p, n, QRectF(10, 10, size.width(), size.height()), state, look, 1.0);
    return img;
}

int distinct(const QImage &img)
{
    QSet<QRgb> c;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            c.insert(img.pixel(x, y));
    return static_cast<int>(c.size());
}

int lit(const QImage &a, const QImage &b)
{
    int d = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            d += a.pixel(x, y) != b.pixel(x, y);
    return d;
}

} // namespace

class WidgetsDrawTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void every_kind_paints_something()
    {
        const Value one = Value::from(0.5);
        const Value text = Value::string("hello");
        const Value series = Value::list({Value::list(
            {Value::array(Array::f64({0, 1, 2, 3})), Value::array(Array::f64({0, 2, 1, 3}))})});
        const Value xy =
            Value::list({Value::array(Array::f64({0, 1, 2})), Value::array(Array::f64({1, 0, 2}))});
        const Value hist =
            Value::list({Value::from(0.0), Value::from(1.0), Value::array(Array::f64({1, 4, 2}))});
        const Value lines = Value::list({Value::string("one"), Value::string("two")});
        struct Case
        {
            const char *kind;
            const Value *state;
        };
        for (const Case &c : {Case{"button", nullptr}, {"toggle", &one},    {"number", &one},
                              {"slider", &one},        {"knob", &one},      {"textedit", &text},
                              {"menu", &one},          {"radio", &one},     {"display", &text},
                              {"led", &one},           {"gauge", &one},     {"bar", &one},
                              {"chart", &series},      {"plot", &xy},       {"xy", &xy},
                              {"histogram", &hist},    {"table", &lines},   {"textlog", &lines},
                              {"video", nullptr},      {"mystery", nullptr}}) {
            const auto img =
                paint(widget(c.kind, {}, {Value::symbol("a"), Value::symbol("b")}), c.state);
            QVERIFY2(distinct(img) > 2, c.kind);
        }
    }

    void every_widget_the_engine_offers_has_an_icon()
    {
        // 06 §7: a new widget without an icon fails here
        const auto reg = nodes_std::make_registry();
        int widgets = 0;
        for (const NodeDoc *d : reg.docs())
            if (d->category == "ui") {
                ++widgets;
                QVERIFY2(has_icon(d->name), d->name.c_str());
            }
        QVERIFY(widgets >= 18);
    }

    void icons_are_drawn_and_differ()
    {
        const Look look = Look::graphite();
        std::vector<QImage> imgs;
        for (const std::string_view k : widget_order()) {
            QImage img = widget_icon(k, 28, look).pixmap(28).toImage();
            QVERIFY2(distinct(img) > 2, std::string(k).c_str()); // not blank
            for (const QImage &o : imgs)
                QVERIFY2(lit(img, o) > 10, std::string(k).c_str()); // no two alike
            imgs.push_back(img);
        }
        QVERIFY(!has_icon("mystery"));
        QImage q = widget_icon("mystery", 28, look).pixmap(28).toImage();
        QVERIFY(distinct(q) > 2); // a "?" is drawn
        // the colours come from the look: another theme paints other pixels
        QVERIFY(lit(widget_icon("slider", 28, look).pixmap(28).toImage(),
                    widget_icon("slider", 28, Look::paper()).pixmap(28).toImage()) > 10);
    }

    void the_state_shows_in_the_pixels()
    {
        // a lit LED differs from an unlit one, and from another colour
        const Value on = Value::from(true), off = Value::from(false);
        QVERIFY(lit(paint(widget("led"), &on), paint(widget("led"), &off)) > 50);
        Attrs blue;
        blue["color"] = Value::symbol("blue");
        QVERIFY(lit(paint(widget("led", blue), &on), paint(widget("led"), &on)) > 50);
        // a slider fills in proportion to its value
        Attrs rng;
        rng["max"] = Value::from(10);
        const Value lo = Value::from(2.0), hi = Value::from(8.0);
        const auto a = paint(widget("slider", rng), &lo, {140, 22});
        const auto b = paint(widget("slider", rng), &hi, {140, 22});
        QVERIFY(lit(a, b) > 100);
        // the toggle shows its cross only when on
        QVERIFY(lit(paint(widget("toggle"), &on, {24, 24}),
                    paint(widget("toggle"), &off, {24, 24})) > 10);
        // the radio's selected row moves
        const Value r0 = Value::from(std::int64_t{0}), r1 = Value::from(std::int64_t{1});
        const auto rad = widget("radio", {}, {Value::symbol("a"), Value::symbol("b")});
        QVERIFY(lit(paint(rad, &r0, {110, 40}), paint(rad, &r1, {110, 40})) > 10);
        // a chart draws its series colour
        const Value series = Value::list({Value::list(
            {Value::array(Array::f64({0, 1, 2})), Value::array(Array::f64({0, 5, 2}))})});
        const auto ch = paint(widget("chart"), &series, {300, 150});
        bool found = false;
        for (int y = 0; y < ch.height() && !found; ++y)
            for (int x = 0; x < ch.width() && !found; ++x) {
                const QColor c = ch.pixelColor(x, y);
                found = std::abs(c.red() - series_colors[0].red()) < 20 &&
                        std::abs(c.green() - series_colors[0].green()) < 20 &&
                        std::abs(c.blue() - series_colors[0].blue()) < 20;
            }
        QVERIFY(found);
        // the display formats numbers with its decimals and unit: different text, different pixels
        Attrs u;
        u["unit"] = Value::symbol("V");
        u["decimals"] = Value::from(2);
        const Value v = Value::from(3.14159);
        QVERIFY(lit(paint(widget("display", u), &v, {110, 36}),
                    paint(widget("display"), &v, {110, 36})) > 20);
    }
};

QTEST_MAIN(WidgetsDrawTest)
#include "widgets_draw_test.moc"
