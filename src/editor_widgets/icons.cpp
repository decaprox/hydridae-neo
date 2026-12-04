#include "hy/editor_widgets/icons.hpp"

#include <algorithm>
#include <cmath>

#include <QPainterPath>
#include <QPixmap>

#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

using editor::Look;
using editor::Rgba;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

// Everything is drawn in a 28 x 28 box and scaled to the target square.
struct Pen
{
    QPainter &p;
    QColor line, weak, accent;
    QColor series0, series1; // the first two chart series

    void stroke(double w = 1.6)
    {
        p.setPen(QPen(line, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
    }
    void faint(double w = 1.2)
    {
        p.setPen(QPen(weak, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
    }
    void fill(const QColor &c)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
    }
};

void box(Pen &k, QRectF r = {3, 7, 22, 14})
{
    k.stroke();
    k.p.drawRoundedRect(r, 3, 3);
}

// bang and toggle look like the widgets themselves (Max): a square, a ring / a cross
void icon_button(Pen &k)
{
    k.stroke(1.6);
    k.p.drawRoundedRect(QRectF(4, 4, 20, 20), 2, 2);
    k.p.setPen(QPen(k.accent, 1.8));
    k.p.drawEllipse(QPointF(14, 14), 6, 6);
}
void icon_toggle(Pen &k)
{
    k.stroke(1.6);
    k.p.drawRoundedRect(QRectF(4, 4, 20, 20), 2, 2);
    k.p.setPen(QPen(k.accent, 2, Qt::SolidLine, Qt::SquareCap));
    k.p.drawLine(QPointF(8.5, 8.5), QPointF(19.5, 19.5));
    k.p.drawLine(QPointF(19.5, 8.5), QPointF(8.5, 19.5));
}
// the gate with a switch: a track with its knob to the right, the track lit (open)
void icon_valve(Pen &k)
{
    k.stroke(1.6);
    k.p.drawRoundedRect(QRectF(3, 7, 22, 14), 2, 2);
    k.p.setPen(QPen(k.accent, 1.4));
    QColor lit = k.accent;
    lit.setAlphaF(0.35f);
    k.p.setBrush(lit);
    k.p.drawRoundedRect(QRectF(6.5, 10.5, 15, 7), 3.5, 3.5);
    k.fill(k.accent);
    k.p.drawEllipse(QPointF(18, 14), 2.6, 2.6);
}
void icon_number(Pen &k)
{
    box(k);
    k.stroke(1.4);
    k.p.drawLine(QPointF(8, 14), QPointF(12, 14)); // a dash and a caret: a number box
    k.p.drawLine(QPointF(16, 11), QPointF(20, 14));
    k.p.drawLine(QPointF(20, 14), QPointF(16, 17));
}
void icon_slider(Pen &k)
{
    k.faint(2.4);
    k.p.drawLine(QPointF(3, 14), QPointF(25, 14));
    k.stroke(2.4);
    k.p.drawLine(QPointF(3, 14), QPointF(15, 14));
    k.fill(k.accent);
    k.p.drawEllipse(QPointF(15, 14), 4, 4);
}
void icon_knob(Pen &k)
{
    k.faint(2);
    k.p.drawArc(QRectF(3, 3, 22, 22), -45 * 16, 270 * 16);
    k.stroke(1.8);
    k.p.drawEllipse(QRectF(8, 8, 12, 12));
    k.p.setPen(QPen(k.accent, 2, Qt::SolidLine, Qt::RoundCap));
    k.p.drawLine(QPointF(14, 14), QPointF(18, 8));
}
void icon_textedit(Pen &k)
{
    box(k);
    k.stroke(1.6);
    k.p.drawLine(QPointF(8, 11), QPointF(8, 17)); // a text cursor and a few letters
    k.faint(1.6);
    k.p.drawLine(QPointF(12, 17), QPointF(20, 17));
}
void icon_menu(Pen &k)
{
    box(k, {3, 5, 22, 10});
    k.fill(k.accent);
    k.p.drawPolygon(QPolygonF({{16, 8}, {22, 8}, {19, 12}}));
    k.faint();
    k.p.drawRect(QRectF(3, 17, 22, 7));
    k.p.drawLine(QPointF(7, 20.5), QPointF(16, 20.5));
}
void icon_radio(Pen &k)
{
    for (int i = 0; i < 3; ++i) {
        const double y = 6 + i * 8;
        k.stroke(1.4);
        k.p.drawEllipse(QPointF(7, y), 3, 3);
        if (i == 1) {
            k.fill(k.accent);
            k.p.drawEllipse(QPointF(7, y), 1.5, 1.5);
        }
        k.faint(1.6);
        k.p.drawLine(QPointF(13, y), QPointF(24, y));
    }
}
void icon_display(Pen &k)
{
    box(k);
    k.stroke(1.8);
    k.p.drawLine(QPointF(8, 17), QPointF(8, 11)); // "12" in a seven-segment hint
    k.p.drawLine(QPointF(12, 11), QPointF(17, 11));
    k.p.drawLine(QPointF(17, 11), QPointF(17, 14));
    k.p.drawLine(QPointF(17, 14), QPointF(12, 14));
    k.p.drawLine(QPointF(12, 14), QPointF(12, 17));
    k.p.drawLine(QPointF(12, 17), QPointF(17, 17));
}
void icon_led(Pen &k)
{
    k.fill(QColor(k.accent.red(), k.accent.green(), k.accent.blue(), 70));
    k.p.drawEllipse(QPointF(14, 14), 11, 11);
    k.fill(k.accent);
    k.p.drawEllipse(QPointF(14, 14), 6, 6);
    k.stroke(1.2);
    k.p.drawEllipse(QPointF(14, 14), 6, 6);
}
void icon_gauge(Pen &k)
{
    k.faint(2);
    k.p.drawArc(QRectF(3, 5, 22, 22), 0, 180 * 16);
    k.stroke(1.4);
    for (int i = 0; i <= 4; ++i) {
        const double a = M_PI * i / 4;
        k.p.drawLine(QPointF(14 + 9 * std::cos(a), 16 - 9 * std::sin(a)),
                     QPointF(14 + 11 * std::cos(a), 16 - 11 * std::sin(a)));
    }
    k.p.setPen(QPen(k.accent, 2, Qt::SolidLine, Qt::RoundCap));
    k.p.drawLine(QPointF(14, 16), QPointF(20, 9));
}
void icon_bar(Pen &k)
{
    k.stroke();
    k.p.drawRoundedRect(QRectF(3, 9, 22, 10), 2, 2);
    k.fill(k.accent);
    k.p.drawRoundedRect(QRectF(5, 11, 11, 6), 1, 1);
}
void axes(Pen &k)
{
    k.faint(1.3);
    k.p.drawLine(QPointF(4, 4), QPointF(4, 24));
    k.p.drawLine(QPointF(4, 24), QPointF(25, 24));
}
void icon_chart(Pen &k)
{
    axes(k);
    QPolygonF a({{4, 20}, {9, 12}, {14, 17}, {19, 7}, {25, 11}});
    k.p.setPen(QPen(k.series0, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    k.p.setBrush(Qt::NoBrush);
    k.p.drawPolyline(a);
    k.p.setPen(QPen(k.series1, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    k.p.drawPolyline(QPolygonF({{4, 14}, {10, 19}, {16, 12}, {25, 18}}));
}
void icon_plot(Pen &k)
{
    axes(k);
    QPainterPath path(QPointF(4, 14));
    path.cubicTo(8, 2, 12, 2, 14.5, 14);
    path.cubicTo(17, 26, 21, 26, 25, 14);
    k.p.setPen(QPen(k.series0, 1.8, Qt::SolidLine, Qt::RoundCap));
    k.p.setBrush(Qt::NoBrush);
    k.p.drawPath(path);
}
void icon_xy(Pen &k)
{
    axes(k);
    k.fill(k.series0);
    for (const QPointF &q : {QPointF(8, 19), {12, 14}, {15, 16}, {19, 9}, {22, 11}, {10, 10}})
        k.p.drawEllipse(q, 1.8, 1.8);
}
void icon_histogram(Pen &k)
{
    axes(k);
    k.fill(k.series0);
    const double h[] = {5, 10, 15, 11, 6};
    for (int i = 0; i < 5; ++i)
        k.p.drawRect(QRectF(6 + i * 3.9, 24 - h[i], 3.4, h[i]));
}
void icon_table(Pen &k)
{
    k.stroke(1.4);
    k.p.drawRoundedRect(QRectF(3, 5, 22, 18), 2, 2);
    k.faint(1.2);
    k.p.drawLine(QPointF(3, 11), QPointF(25, 11));
    k.p.drawLine(QPointF(3, 17), QPointF(25, 17));
    k.p.drawLine(QPointF(11, 5), QPointF(11, 23));
}
// a console: lines that came in, each after a prompt, the newest with a cursor
void icon_textlog(Pen &k)
{
    k.stroke(1.4);
    k.p.drawRoundedRect(QRectF(3, 4, 22, 20), 2, 2);
    for (int i = 0; i < 3; ++i) {
        const double y = 9 + i * 5;
        k.stroke(1.2);
        k.p.drawPolyline(QPolygonF({{6.5, y - 1.6}, {8.5, y}, {6.5, y + 1.6}})); // ">"
        k.faint(1.6);
        if (i < 2)
            k.p.drawLine(QPointF(11, y), QPointF(i == 0 ? 21 : 18, y));
    }
    k.fill(k.accent); // the cursor of the newest line
    k.p.drawRect(QRectF(11, 17.2, 3, 3.6));
}
void icon_logic(Pen &k)
{
    k.stroke(1.6);
    QPolygonF a({{3, 10}, {8, 10}, {8, 4}, {14, 4}, {14, 10}, {25, 10}});
    k.p.drawPolyline(a);
    k.p.setPen(QPen(k.series1, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    k.p.drawPolyline(QPolygonF({{3, 24}, {10, 24}, {10, 17}, {18, 17}, {18, 24}, {25, 24}}));
}
void icon_video(Pen &k)
{
    box(k, {3, 5, 22, 18});
    k.fill(k.accent);
    k.p.drawPolygon(QPolygonF({{11, 10}, {11, 18}, {18, 14}}));
}
void icon_message(Pen &k)
{
    // a Max message box: a frame with a notch on the right, and a line of text
    k.stroke(1.6);
    k.p.drawPolygon(QPolygonF({{3, 7}, {25, 7}, {21, 14}, {25, 21}, {3, 21}}));
    k.p.setPen(QPen(k.accent, 2, Qt::SolidLine, Qt::RoundCap));
    k.p.drawLine(QPointF(7, 14), QPointF(15, 14));
}
void icon_scope(Pen &k)
{
    k.stroke(1.5);
    k.p.drawRoundedRect(QRectF(3, 4, 22, 20), 3, 3);
    k.faint(1.0);
    k.p.drawLine(QPointF(3, 14), QPointF(25, 14));
    k.p.drawLine(QPointF(14, 4), QPointF(14, 24));
    QPainterPath wave(QPointF(4, 14));
    wave.cubicTo(8, 4, 11, 4, 14, 14);
    wave.cubicTo(17, 24, 20, 24, 24, 14);
    k.p.setPen(QPen(k.accent, 1.8, Qt::SolidLine, Qt::RoundCap));
    k.p.setBrush(Qt::NoBrush);
    k.p.drawPath(wave);
}
// a sheet with its corner folded down: a heading and text
void icon_note(Pen &k)
{
    k.stroke(1.4);
    k.p.drawPolygon(QPolygonF({{5, 3}, {18, 3}, {23, 8}, {23, 25}, {5, 25}}));
    k.p.drawPolyline(QPolygonF({{18, 3}, {18, 8}, {23, 8}}));   // the fold
    k.p.setPen(QPen(k.accent, 2, Qt::SolidLine, Qt::RoundCap)); // a heading, then the text
    k.p.drawLine(QPointF(8.5, 9), QPointF(14, 9));
    k.faint(1.6);
    for (int i = 0; i < 3; ++i)
        k.p.drawLine(QPointF(8.5, 14 + i * 3.8), QPointF(i == 2 ? 15 : 19.5, 14 + i * 3.8));
}
void icon_unknown(Pen &k)
{
    k.faint(1.4);
    k.p.setPen(QPen(k.weak, 1.0));
    k.p.drawRoundedRect(QRectF(3, 3, 22, 22), 3, 3);
    k.p.setPen(k.line);
    QFont f = k.p.font();
    f.setPixelSize(16);
    f.setBold(true);
    k.p.setFont(f);
    k.p.drawText(QRectF(3, 3, 22, 22), Qt::AlignCenter, QStringLiteral("?"));
}

} // namespace

namespace {

using Fn = void (*)(Pen &);

/// The drawing of every kind, by its name (not by its place in `widget_order()`: a kind added
/// there must not shift the others onto the wrong pictures).
Fn icon_of(std::string_view kind) noexcept
{
    static constexpr std::pair<std::string_view, Fn> table[] = {
        {"button", icon_button},   {"message", icon_message},
        {"toggle", icon_toggle},   {"valve", icon_valve},
        {"number", icon_number},   {"slider", icon_slider},
        {"knob", icon_knob},       {"textedit", icon_textedit},
        {"menu", icon_menu},       {"radio", icon_radio},
        {"display", icon_display}, {"led", icon_led},
        {"gauge", icon_gauge},     {"bar", icon_bar},
        {"chart", icon_chart},     {"plot", icon_plot},
        {"xy", icon_xy},           {"histogram", icon_histogram},
        {"scope", icon_scope},     {"table", icon_table},
        {"textlog", icon_textlog}, {"logic", icon_logic},
        {"video", icon_video},     {"note", icon_note}};
    for (const auto &[name, fn] : table)
        if (name == kind)
            return fn;
    return nullptr;
}

} // namespace

bool has_icon(std::string_view kind) noexcept
{
    return icon_of(kind) != nullptr;
}

void draw_icon(QPainter &p, std::string_view kind, const QRectF &rect, const Look &look)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const double side = std::min(rect.width(), rect.height());
    p.translate(rect.center() - QPointF(side / 2, side / 2));
    p.scale(side / 28.0, side / 28.0);
    Pen k{p,
          qc(look.text),
          qc(look.weak),
          qc(look.selection),
          qc(look.series[0]),
          qc(look.series[1])};
    const Fn fn = icon_of(kind);
    (fn ? fn : icon_unknown)(k);
    p.restore();
}

Look monochrome(Look l)
{
    for (Rgba *c : {&l.data_number, &l.data_bang, &l.data_bool, &l.data_text, &l.data_list,
                    &l.data_array, &l.data_error, &l.data_any, &l.selection, &l.error})
        *c = l.text;
    for (Rgba &c : l.series)
        c = l.text;
    return l;
}

QIcon widget_icon(std::string_view kind, int size, const Look &look)
{
    const qreal dpr = 2;
    QPixmap pm(static_cast<int>(size * dpr), static_cast<int>(size * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    draw_icon(p, kind, QRectF(0, 0, size, size), look);
    p.end();
    return QIcon(pm);
}

} // namespace hy::editor_widgets
