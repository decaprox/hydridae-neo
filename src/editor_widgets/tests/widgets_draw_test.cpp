// Every widget kind painted with a state: not blank, and the state shows in the pixels.
#include <QBuffer>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QtTest/QtTest>

#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/icons.hpp"
#include "hy/editor_widgets/style.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "pen_spy.hpp"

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

QImage paint(const protocol::NodeView &n, const Value *state, QSizeF size = {160, 100},
             double flash = 0)
{
    QImage img(static_cast<int>(size.width()) + 20, static_cast<int>(size.height()) + 20,
               QImage::Format_ARGB32);
    const Look look = Look::dark();
    img.fill(QColor(look.bg.r, look.bg.g, look.bg.b));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, false);
    draw_widget(p, n, QRectF(10, 10, size.width(), size.height()), state, look, 1.0, flash);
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
            // the block has the colour of the canvas now (M12-01): blank is one colour, not two
            QVERIFY2(distinct(img) > 1, c.kind);
        }
    }

    void the_application_style_is_built_from_the_look()
    {
        // M12-01: no Gruvbox, straight corners, thin scroll bars without arrows
        for (const Look &look : {Look::dark(), Look::light()}) {
            const QString css = app_stylesheet(look);
            const auto rgba = [](Rgba c) {
                return QStringLiteral("rgba(%1,%2,%3,").arg(c.r).arg(c.g).arg(c.b);
            };
            QVERIFY(css.contains(rgba(look.bg)));
            QVERIFY(css.contains(rgba(look.panel)));
            QVERIFY(css.contains(rgba(look.scroll))); // the handle of a scroll bar
            QVERIFY(css.contains(rgba(look.selection)));
            QVERIFY(!css.contains(QStringLiteral("radius")));
            QVERIFY(css.contains(QStringLiteral("QScrollBar::add-line")));
            for (const char *gruvbox : {"40,40,40", "235,219,178", "251,241,199", "60,56,54"})
                QVERIFY2(!css.contains(QLatin1String(gruvbox)), gruvbox);
        }
        QVERIFY(app_stylesheet(Look::dark()) != app_stylesheet(Look::light()));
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
        for (const std::string_view k : widget_order()) // every kind of the palette, by name
            QVERIFY2(has_icon(k), std::string(k).c_str());
    }

    void each_kind_has_its_own_picture()
    {
        // a kind added in the middle of the order must not shift the others (owner, 2026-12-04):
        // the toggle is still the cross, the gate its switch, the number box its own
        const Look look = Look::dark();
        const auto img = [&](std::string_view k) {
            return widget_icon(k, 28, look).pixmap(28).toImage();
        };
        QVERIFY(lit(img("toggle"), img("valve")) > 10);
        QVERIFY(lit(img("valve"), img("number")) > 10);
        // the toggle's picture has the cross: its two diagonals are lit at the middle
        const QImage t = img("toggle");
        QVERIFY(qAlpha(t.pixel(t.width() / 2, t.height() / 2)) > 0);
    }

    void icons_are_drawn_and_differ()
    {
        const Look look = Look::dark();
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
                    widget_icon("slider", 28, Look::light()).pixmap(28).toImage()) > 10);
    }

    void gallery_for_the_eyes()
    {
        const QString dir = qEnvironmentVariable("HY_SCREENSHOTS");
        if (dir.isEmpty())
            QSKIP("set HY_SCREENSHOTS to write the picture");
        const Value one = Value::from(0.6), on = Value::from(true),
                    n3 = Value::from(std::int64_t{1});
        const Value s1 =
            Value::list({Value::list({Value::array(Array::f64({-10, -8, -6, -4, -2, 0})),
                                      Value::array(Array::f64({0.2, 0.9, 0.3, 0.7, 0.4, 0.8}))}),
                         Value::list({Value::array(Array::f64({-10, -5, 0})),
                                      Value::array(Array::f64({0.1, 0.5, 0.3}))})});
        std::vector<Value> eight; // eight series: every colour of the palette of series
        for (int k = 0; k < 8; ++k)
            eight.push_back(
                Value::list({Value::array(Array::f64({-10, -5, 0})),
                             Value::array(Array::f64({0.1 * k, 0.1 * k + 0.2, 0.1 * k + 0.1}))}));
        const Value s8 = Value::list(eight);
        const Value xy = Value::list(
            {Value::array(Array::f64({0, 1, 2, 3})), Value::array(Array::f64({0, 2, 1, 3}))});
        const Value hist = Value::list(
            {Value::from(0.0), Value::from(1.0), Value::array(Array::f64({1, 4, 7, 3, 2}))});
        const Value rows = Value::list({Value::string("12"), Value::string("34")});
        struct Item
        {
            const char *k;
            const Value *st;
            QSizeF size;
            double flash;
            Attrs attrs;
            bool locked = false; // run mode
        };
        Attrs lbl;
        lbl["label"] = Value::symbol("hi");
        std::vector<double> w1, w2;
        for (int i = 0; i < 400; ++i) {
            w1.push_back(std::sin(i * 0.15));
            w2.push_back(0.5 * std::sin(i * 0.3 + 1));
        }
        const Value wave =
            Value::list({Value::array(Array::f64(w1)), Value::array(Array::f64(w2))});
        Attrs trig;
        trig["trigger"] = Value::from(0.0);
        trig["samples"] = Value::from(300);
        Attrs note;
        note["text"] = Value::string(
            "# Notes\n\nA **note** in *Markdown*:\n\n- never over other objects\n- `code` too");
        const Value log = Value::list(
            {Value::string("12:00:01 started"),
             Value::string("12:00:02 a long line of the log goes on over the next lines of the "
                           "widget instead of being cut off at its right edge"),
             Value::string("12:00:03 done")});
        const std::vector<Item> items = {{"button", nullptr, {30, 30}, 0, {}},
                                         {"button", nullptr, {30, 30}, 1, {}},
                                         {"toggle", nullptr, {24, 24}, 0, {}},
                                         {"toggle", &on, {24, 24}, 0, {}},
                                         {"number", &one, {80, 22}, 0, {}},
                                         {"slider", &one, {140, 22}, 0, {}},
                                         {"slider", &one, {24, 90}, 0, {}},
                                         {"knob", &one, {50, 50}, 0, lbl},
                                         {"display", &one, {110, 36}, 0, {}},
                                         {"led", &on, {24, 24}, 0, {}},
                                         {"gauge", &one, {130, 100}, 0, {}},
                                         {"bar", &one, {22, 100}, 0, {}},
                                         {"radio", &n3, {110, 58}, 0, {}},
                                         {"menu", &n3, {130, 22}, 0, {}},
                                         {"chart", &s1, {300, 150}, 0, {}},
                                         {"xy", &xy, {200, 150}, 0, {}},
                                         {"chart", &s8, {300, 150}, 0, {}},
                                         {"histogram", &hist, {240, 140}, 0, {}},
                                         {"table", &rows, {240, 80}, 0, {}},
                                         {"note", nullptr, {240, 100}, 0, note},
                                         {"message", nullptr, {80, 22}, 0, {}},
                                         {"message", nullptr, {80, 22}, 1, {}},
                                         {"scope", &wave, {300, 200}, 0, trig},
                                         {"textlog", &log, {240, 110}, 0, {}},
                                         {"note", nullptr, {240, 100}, 0, note, true}};
        // one sheet per theme: the pictures are shown to the owner next to the mock-up
        for (const auto &[theme_name, look] :
             {std::pair<const char *, Look>{"dark", Look::dark()},
              std::pair<const char *, Look>{"light", Look::light()}}) {
            QImage sheet(900, 900, QImage::Format_ARGB32);
            sheet.fill(QColor(look.bg.r, look.bg.g, look.bg.b));
            QPainter p(&sheet);
            p.setRenderHint(QPainter::Antialiasing);
            double x = 10, y = 24, row = 0;
            for (const Item &it : items) {
                if (x + it.size.width() > 890) {
                    x = 10;
                    y += row + 30;
                    row = 0;
                }
                draw_widget(p,
                            widget(it.k, it.attrs,
                                   {Value::symbol("a"), Value::symbol("b"), Value::symbol("c")}),
                            QRectF(x, y, it.size.width(), it.size.height()), it.st, look, 1.0,
                            it.flash, nullptr, it.locked);
                x += it.size.width() + 16;
                row = std::max(row, it.size.height());
            }
            p.end();
            sheet.save(dir + "/widgets-" + theme_name + ".png");
        }
    }

    void no_icon_and_no_series_is_dashed()
    {
        const Look look = Look::dark();
        PenSpy spy({200, 200});
        QPainter p(&spy);
        for (const std::string_view kind : widget_order())
            draw_icon(p, kind, QRectF(0, 0, 28, 28), look);
        draw_icon(p, "no such kind", QRectF(0, 0, 28, 28), look);
        const Value series = Value::list({Value::list({Value::array(Array::f64({0, 1, 2})),
                                                       Value::array(Array::f64({0, 2, 1}))}),
                                          Value::list({Value::array(Array::f64({0, 1, 2})),
                                                       Value::array(Array::f64({2, 0, 1}))})});
        for (const char *kind : {"chart", "xy", "scope"})
            draw_widget(p, widget(kind), QRectF(0, 0, 200, 120), &series, look, 1.0);
        p.end();
        QVERIFY(spy.used());
        QVERIFY(!spy.dashed());
    }

    void a_note_renders_markdown_inside_its_frame()
    {
        Attrs a;
        a["text"] = Value::string("# Title\n\nsome **bold** text and a list:\n\n- one\n- two");
        const auto n = widget("note", a);
        const QImage img = paint(n, nullptr, {160, 100});
        QVERIFY(distinct(img) > 4);
        // nothing is drawn outside the frame: the margin of 10 px keeps the background
        const QRgb bg = img.pixel(2, 2);
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if (x < 9 || x > 171 || y < 9 || y > 111)
                    QCOMPARE(img.pixel(x, y), bg);
        // other text, other pixels; empty text: just the frame
        a["text"] = Value::string("plain");
        QVERIFY(lit(img, paint(widget("note", a), nullptr, {160, 100})) > 50);
        // a long text is clipped, not spilled
        a["text"] = Value::string(std::string(2000, 'x') + "\n\n" + std::string(2000, 'y'));
        const QImage big = paint(widget("note", a), nullptr, {160, 100});
        QCOMPARE(big.pixel(2, 2), bg);
        QCOMPARE(big.pixel(175, 115), bg);
    }

    void a_note_is_dashed_when_editing_and_bare_when_locked()
    {
        const Look look = Look::dark();
        Attrs a;
        a["text"] = Value::string("hello");
        const auto n = widget("note", a);
        {
            PenSpy spy({200, 200});
            QPainter p(&spy);
            draw_widget(p, n, QRectF(0, 0, 160, 100), nullptr, look, 1.0);
            p.end();
            QVERIFY(spy.dashed()); // edit mode: a dashed frame
        }
        {
            PenSpy spy({200, 200});
            QPainter p(&spy);
            draw_widget(p, n, QRectF(0, 0, 160, 100), nullptr, look, 1.0, 0, nullptr, true);
            p.end();
            QVERIFY(!spy.dashed());
        }
        // locked: no frame, no fill - an empty note leaves the background as it was
        QImage img(180, 120, QImage::Format_ARGB32);
        const QColor bg(look.bg.r, look.bg.g, look.bg.b);
        img.fill(bg);
        QImage before = img;
        {
            QPainter p(&img);
            draw_widget(p, widget("note"), QRectF(10, 10, 160, 100), nullptr, look, 1.0, 0, nullptr,
                        true);
        }
        QCOMPARE(img, before);
        // with text: only the text is drawn, the frame's place stays background
        {
            QPainter p(&img);
            draw_widget(p, n, QRectF(10, 10, 160, 100), nullptr, look, 1.0, 0, nullptr, true);
        }
        QVERIFY(lit(img, before) > 10);
        for (int x = 10; x < 170; ++x) {
            QCOMPARE(img.pixel(x, 10), bg.rgb());
            QCOMPARE(img.pixel(x, 109), bg.rgb());
        }
        // edit mode: the frame is there
        QImage edit = before;
        {
            QPainter p(&edit);
            draw_widget(p, n, QRectF(10, 10, 160, 100), nullptr, look, 1.0);
        }
        QVERIFY(lit(edit, img) > 200);
    }

    void the_wire_to_the_first_inlet_does_not_cover_the_label()
    {
        const Look look = Look::dark();
        const QRgb bg = qRgb(look.bg.r, look.bg.g, look.bg.b);
        // the first column above the widget (its left edge is 10) with ink of the label
        const auto starts = [&](std::size_t inlets, bool wired) {
            Attrs a;
            a["label"] = Value::symbol("HHH");
            auto n = widget("led", a);
            n.ports.inlets.resize(inlets);
            QImage img(200, 160, QImage::Format_ARGB32);
            img.fill(bg);
            {
                QPainter p(&img);
                draw_widget(p, n, QRectF(10, 40, 160, 100), nullptr, look, 1.0, 0, nullptr, false,
                            wired);
            }
            for (int x = 0; x < img.width(); ++x)
                for (int y = 20; y < 37; ++y)
                    if (img.pixel(x, y) != bg)
                        return x;
            return -1;
        };
        const int port = static_cast<int>(port_w);
        const int plain = starts(1, false); // the panel
        QVERIFY(plain >= 10 && plain < 10 + port);
        QCOMPARE(starts(1, true), plain + port);
        QCOMPARE(starts(0, true), plain); // nothing comes from above
    }

    void a_textlog_wraps_long_lines()
    {
        // one entry far wider than the widget: it goes on over the next lines, not cut off
        const Value one = Value::list({Value::string(std::string(60, 'w'))});
        const QImage img = paint(widget("textlog"), &one, {160, 100});
        const QImage empty = paint(widget("textlog"), nullptr, {160, 100});
        const auto inked_rows = [&](int y0, int y1) {
            int d = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = 14; x < 160; ++x)
                    d += img.pixel(x, y) != empty.pixel(x, y);
            return d;
        };
        // rows of text: 14 px each from the top + 2 (the widget starts at 10)
        QVERIFY(inked_rows(12, 26) > 20);
        QVERIFY(inked_rows(26, 40) > 20);
        QVERIFY(inked_rows(40, 54) > 20);
        // words break at the space; a short line is one row
        const Value words = Value::list({Value::string("short")});
        const QImage s = paint(widget("textlog"), &words, {160, 100});
        int second = 0;
        for (int y = 26; y < 40; ++y)
            for (int x = 14; x < 160; ++x)
                second += s.pixel(x, y) != empty.pixel(x, y);
        QCOMPARE(second, 0);
    }

    void message_and_scope_render_and_react()
    {
        // a message box lights when it fires
        QVERIFY(lit(paint(widget("message", {}, {Value::from(1)}), nullptr, {80, 22}),
                    paint(widget("message", {}, {Value::from(1)}), nullptr, {80, 22}, 1.0)) > 20);
        // a scope: a trace appears, the trigger level shifts it
        std::vector<double> w;
        for (int i = 0; i < 400; ++i)
            w.push_back(std::sin(i * 0.15));
        const Value wave = Value::list({Value::array(Array::f64(w))});
        const auto empty = paint(widget("scope"), nullptr, {300, 200});
        const auto drawn = paint(widget("scope"), &wave, {300, 200});
        QVERIFY(lit(empty, drawn) > 200);
        Attrs t;
        t["trigger"] = Value::from(0.5);
        QVERIFY(lit(drawn, paint(widget("scope", t), &wave, {300, 200})) > 100);
    }

    void a_dense_chart_keeps_its_spikes_and_draws_fast()
    {
        // 20000 points of noise in 300 pixels, one sample far up: the min/max of each column
        // keeps it; a frame of them is a few ms (stroked as one path it was ~400 ms)
        std::vector<double> t(20000), v(20000);
        for (std::size_t i = 0; i < t.size(); ++i) {
            t[i] = static_cast<double>(i) / 100.0;
            v[i] = 0.1 + 0.4 * static_cast<double>((i * 7919) % 13) / 13.0;
        }
        v[12345] = 0.9;
        const Value series =
            Value::list({Value::list({Value::array(Array::f64(t)), Value::array(Array::f64(v))})});
        Attrs range;
        range["min"] = Value::from(0.0);
        range["max"] = Value::from(1.0);
        paint(widget("chart", range), &series, {300, 150}); // fonts and caches warm
        QElapsedTimer clock;
        clock.start();
        const QImage img = paint(widget("chart", range), &series, {300, 150});
        QVERIFY2(clock.elapsed() < 100, qPrintable(QString::number(clock.elapsed())));
        const Rgba col = Look::dark().series[0];
        int top = img.height();
        for (int y = 0; y < img.height() && top == img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (std::abs(c.red() - col.r) < 40 && std::abs(c.green() - col.g) < 40 &&
                    std::abs(c.blue() - col.b) < 40) {
                    top = y;
                    break;
                }
            }
        QVERIFY2(top < img.height() / 3, qPrintable(QString::number(top))); // the spike is there
    }

    void the_lines_of_chart_series_are_solid()
    {
        // two horizontal series on a fixed range: a dashed pen would leave gaps in the runs
        // (M12-01: wires and series are solid, the type is told by colour)
        const auto line = [](double a, double b) {
            return Value::list(
                {Value::array(Array::f64({-10, 0})), Value::array(Array::f64({a, b}))});
        };
        const Value series = Value::list({line(0.3, 0.3), line(0.7, 0.7)});
        Attrs range;
        range["min"] = Value::from(0.0);
        range["max"] = Value::from(1.0);
        const QImage img = paint(widget("chart", range), &series, {300, 150});
        const Look look = Look::dark();
        for (const std::size_t k : {std::size_t{0}, std::size_t{1}}) {
            const Rgba col = look.series[k];
            const auto is_col = [&](int x, int y) {
                const QColor c = img.pixelColor(x, y);
                return std::abs(c.red() - col.r) < 30 && std::abs(c.green() - col.g) < 30 &&
                       std::abs(c.blue() - col.b) < 30;
            };
            int best_y = -1, best_n = 0;
            for (int y = 0; y < img.height(); ++y) {
                int n = 0;
                for (int x = 0; x < img.width(); ++x)
                    n += is_col(x, y);
                if (n > best_n)
                    best_n = n, best_y = y;
            }
            QVERIFY2(best_n > 150, qPrintable(QString::number(k))); // the run is long
            int first = img.width(), last = -1;
            for (int x = 0; x < img.width(); ++x)
                if (is_col(x, best_y))
                    first = std::min(first, x), last = std::max(last, x);
            for (int x = first; x <= last; ++x)
                QVERIFY2(is_col(x, best_y - 1) || is_col(x, best_y) || is_col(x, best_y + 1),
                         qPrintable(QStringLiteral("series %1 has a gap at x=%2").arg(k).arg(x)));
        }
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
                found = std::abs(c.red() - Look::dark().series[0].r) < 20 &&
                        std::abs(c.green() - Look::dark().series[0].g) < 20 &&
                        std::abs(c.blue() - Look::dark().series[0].b) < 20;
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

    // M6-01: the video widget draws the JPEG of its region, a pixel grid from 8x, the inspector
    // label and the ROI being drawn
    void video()
    {
        QImage src(64, 48, QImage::Format_RGB888);
        src.fill(QColor(200, 30, 30));
        QByteArray jpg;
        QBuffer buf(&jpg);
        buf.open(QIODevice::WriteOnly);
        QVERIFY(src.save(&buf, "JPEG", 90));
        const auto i = [](std::int64_t x) { return Value::from(x); };
        std::map<Symbol, Value> d{{Symbol::intern("jpeg"),
                                   Value::bytes(std::vector<std::uint8_t>(jpg.begin(), jpg.end()))},
                                  {Symbol::intern("w"), i(64)},
                                  {Symbol::intern("h"), i(48)}};
        const Value whole = Value::dict(d);
        const QImage decoded = video_image(whole);
        QCOMPARE(decoded.size(), QSize(64, 48));
        QVERIFY(video_image(whole) == decoded); // from the cache
        QVERIFY(video_image(Value::bang()).isNull());

        const auto n = widget("video");
        const QImage plain = paint(n, &whole, {320, 240});
        const QColor mid = plain.pixelColor(170, 130);
        QVERIFY(mid.red() > 150 && mid.green() < 80); // the frame fills the widget

        VideoOverlay o;
        o.view.zoom_at({170, 130}, 10, {10, 10, 320, 240}, 64, 48); // the grid from 8x
        d[Symbol::intern("view")] = Value::list({i(29), i(21), i(6), i(5)});
        d[Symbol::intern("probe")] =
            Value::dict({{Symbol::intern("x"), i(31)},
                         {Symbol::intern("y"), i(23)},
                         {Symbol::intern("px"), Value::list({i(30), i(30), i(200)})}});
        const Value zoomed = Value::dict(d);
        const auto draw = [&](const VideoOverlay *ov) {
            QImage img(340, 260, QImage::Format_ARGB32);
            img.fill(Qt::black);
            QPainter p(&img);
            draw_widget(p, n, QRectF(10, 10, 320, 240), &zoomed, Look::dark(), 1.0, 0, ov);
            return img;
        };
        const QImage gridded = draw(&o);
        VideoOverlay low = o;
        low.view.zoom = 4;
        QVERIFY(lit(gridded, draw(&low)) > 200); // the grid lines
        o.cursor = Vec2{100, 100};
        const QImage labelled = draw(&o);
        int white = 0; // the label: white text on a dark box below and right of the pointer
        for (int y = 100; y < 140; ++y)
            for (int x = 100; x < 330; ++x)
                white += labelled.pixelColor(x, y).lightness() > 220;
        QVERIFY(white > 20);
        QCOMPARE(QString::fromStdString(probe_label(zoomed)),
                 QStringLiteral("31 23 \u00b7 30 30 200"));
        o.cursor.reset();
        o.roi = FrameRect{29, 21, 3, 3};
        QVERIFY(lit(draw(&o), gridded) > 30);
    }

    // the palette's icons are monochrome: no pixel with a colour (owner, 2026-12-03)
    void palette_icons_are_monochrome()
    {
        const Look mono = monochrome(Look::dark());
        for (const char *kind : {"chart", "led", "scope", "button", "histogram", "xy"}) {
            const QImage img = widget_icon(kind, 32, mono).pixmap(32).toImage();
            int inked = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    if (c.alpha() < 40)
                        continue;
                    ++inked;
                    QVERIFY2(std::abs(c.red() - c.green()) < 12 &&
                                 std::abs(c.green() - c.blue()) < 12,
                             kind);
                }
            QVERIFY2(inked > 10, kind);
        }
    }
};

QTEST_MAIN(WidgetsDrawTest)
#include "widgets_draw_test.moc"
