#include "hy/editor_widgets/widgets_draw.hpp"
#include "hy/editor_widgets/plot_view.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <tuple>

#include <QAbstractTextDocumentLayout>
#include <QFontMetricsF>
#include <QImage>
#include <QPainterPath>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextLayout>

#include "hy/editor_core/widgets_model.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

namespace {

constexpr double thin = static_cast<double>(line_thin);
constexpr double normal = static_cast<double>(line_normal);
constexpr double heavy = static_cast<double>(line_heavy);

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

std::vector<double> numbers(const Value &v)
{
    std::vector<double> out;
    if (const auto *a = v.get_if<Array>()) {
        for (std::size_t i = 0; i < a->size(); ++i)
            if (const auto x = a->get_f64(i))
                out.push_back(*x);
    }
    return out;
}

const std::vector<Value> *list_of(const Value *v)
{
    if (!v)
        return nullptr;
    const auto *l = v->get_if<ListPtr>();
    return l ? &**l : nullptr;
}

struct Ctx
{
    QPainter &p;
    const NodeView &n;
    QRectF r;
    const Value *state;
    const Look &look;
    double z;
    double flash = 0;    // 0..1: a button that has just been pressed
    bool locked = false; // run mode
    double num(double dflt = 0) const { return state ? state->as_f64().value_or(dflt) : dflt; }
    QFont font(double px) const
    {
        QFont f(QStringLiteral("monospace"));
        f.setStyleHint(QFont::Monospace);
        f.setPixelSize(std::max(6, static_cast<int>(px * z)));
        return f;
    }
    void text(const QRectF &box, const QString &s, int align = Qt::AlignCenter,
              double px = 11) const
    {
        p.setFont(font(px));
        p.setPen(qc(look.text));
        p.drawText(box, align, s);
    }
    QColor accent() const { return qc(look.selection); }
};

/// The colour of chart series `k` (06 §5; the colours of the theme, M12-01).
QColor series_ink(const Ctx &c, std::size_t k)
{
    return qc(c.look.series_color(k));
}

void frame(Ctx &c, bool fill = true)
{
    c.p.setBrush(fill ? QBrush(qc(c.look.node)) : QBrush(Qt::NoBrush));
    c.p.setPen(QPen(qc(c.look.frame), heavy)); // the outline of a widget
    c.p.drawRect(c.r);
}

QString display_text(const Ctx &c)
{
    if (!c.state || *c.state == Value::bang())
        return {};
    if (c.state->is_number() && !c.state->get_if<bool>()) {
        const Attrs &a = c.n.attrs;
        return QString::fromStdString(fmt_num(c.num(), widget_decimals(a), widget_unit(a)));
    }
    return QString::fromStdString(to_string(*c.state));
}

QString tick(double v); // defined with the charts

// Max's bang: a square frame with a ring; the ring fills for a moment when the button fires.
void draw_button(Ctx &c)
{
    frame(c);
    const double side = std::min(c.r.width(), c.r.height());
    const double rad = side * 0.32;
    QColor fill = c.accent();
    fill.setAlphaF(static_cast<float>(std::clamp(c.flash, 0.0, 1.0)));
    c.p.setBrush(c.flash > 0 ? QBrush(fill) : QBrush(Qt::NoBrush));
    c.p.setPen(QPen(qc(c.look.frame), heavy));
    c.p.drawEllipse(c.r.center(), rad, rad);
}

// Max's toggle: a square frame; when on, a cross from corner to corner.
void draw_toggle(Ctx &c)
{
    frame(c);
    if (c.state && c.state->is_truthy()) {
        c.p.setPen(QPen(c.accent(), heavy, Qt::SolidLine, Qt::SquareCap));
        const QRectF in = c.r.adjusted(c.r.width() * 0.16, c.r.height() * 0.16, -c.r.width() * 0.16,
                                       -c.r.height() * 0.16);
        c.p.drawLine(in.topLeft(), in.bottomRight());
        c.p.drawLine(in.topRight(), in.bottomLeft());
    }
}

// A gate with a switch: a frame with a track and a knob; open — the knob right, the track lit,
// a line through the gate (messages pass); closed — the knob left, the line broken.
void draw_valve(Ctx &c)
{
    frame(c);
    const bool open = c.state && c.state->is_truthy();
    const QRectF in = c.r.adjusted(c.r.width() * 0.12, c.r.height() * 0.22, -c.r.width() * 0.12,
                                   -c.r.height() * 0.22);
    const double rad = in.height() / 2;
    QColor track = c.accent();
    track.setAlphaF(open ? 0.45f : 0.0f);
    c.p.setRenderHint(QPainter::Antialiasing, true);
    c.p.setBrush(open ? QBrush(track) : QBrush(Qt::NoBrush));
    c.p.setPen(QPen(open ? c.accent() : qc(c.look.frame), normal));
    c.p.drawRoundedRect(in, rad, rad);
    const QPointF knob(open ? in.right() - rad : in.left() + rad, in.center().y());
    c.p.setBrush(open ? c.accent() : qc(c.look.frame));
    c.p.setPen(Qt::NoPen);
    c.p.drawEllipse(knob, rad * 0.78, rad * 0.78);
}

// A Max message box: a frame with a notch cut into its right side; it lights when it fires.
void draw_message(Ctx &c)
{
    const QRectF r = c.r;
    const double notch = std::min(8.0 * c.z, r.width() / 4);
    const QPolygonF poly{r.topLeft(), r.topRight(), QPointF(r.right() - notch, r.center().y()),
                         r.bottomRight(), r.bottomLeft()};
    QColor fill = qc(c.look.node);
    if (c.flash > 0) {
        QColor a = c.accent();
        a.setAlphaF(static_cast<float>(std::clamp(c.flash, 0.0, 1.0)) * 0.6f);
        fill = QColor::fromRgbF(fill.redF() * (1 - a.alphaF()) + a.redF() * a.alphaF(),
                                fill.greenF() * (1 - a.alphaF()) + a.greenF() * a.alphaF(),
                                fill.blueF() * (1 - a.alphaF()) + a.blueF() * a.alphaF());
    }
    c.p.setBrush(fill);
    c.p.setPen(QPen(qc(c.look.frame), heavy));
    c.p.drawPolygon(poly);
    QString text;
    for (const Value &a : c.n.args)
        text += (text.isEmpty() ? QString() : QStringLiteral(" ")) +
                QString::fromStdString(to_string(a));
    c.text(QRectF(r.left() + 6 * c.z, r.top(), r.width() - 6 * c.z - notch, r.height()), text,
           Qt::AlignVCenter | Qt::AlignLeft, 12);
}

// An oscilloscope screen: ten by eight divisions, the traces of the channels (with a soft glow),
// and a trigger: with `@trigger`, a trace starts at the first rising edge through that level.
void draw_scope(Ctx &c)
{
    frame(c);
    std::vector<std::vector<double>> chans;
    if (const auto *l = list_of(c.state))
        for (const Value &v : *l)
            chans.push_back(numbers(v));
    const auto attr = [&](const char *k) -> std::optional<double> {
        const auto it = c.n.attrs.find(k);
        return it == c.n.attrs.end() ? std::nullopt : it->second.as_f64();
    };
    const auto want = static_cast<std::size_t>(std::max(attr("samples").value_or(512), 16.0));
    const auto trig = attr("trigger");
    double lo = attr("min").value_or(1e300), hi = attr("max").value_or(-1e300);
    if (!attr("min") || !attr("max")) {
        for (const auto &ch : chans)
            for (const double v : ch) {
                if (!attr("min"))
                    lo = std::min(lo, v);
                if (!attr("max"))
                    hi = std::max(hi, v);
            }
        if (lo > hi)
            lo = -1, hi = 1;
        if (!attr("min") && !attr("max")) {
            const double pad = (hi - lo) * 0.1 + 1e-9;
            lo -= pad, hi += pad;
        }
    }
    if (hi <= lo)
        hi = lo + 1;
    const QRectF s = c.r.adjusted(4 * c.z, 4 * c.z, -4 * c.z, -4 * c.z);
    // the graticule: 10 x 8 divisions, the centre lines stronger, tick marks on them
    c.p.setBrush(Qt::NoBrush);
    for (int i = 0; i <= 10; ++i) {
        c.p.setPen(QPen(qc(i == 5 ? c.look.frame : c.look.grid_widget), 1));
        const double x = s.left() + s.width() * i / 10;
        c.p.drawLine(QPointF(x, s.top()), QPointF(x, s.bottom()));
    }
    for (int j = 0; j <= 8; ++j) {
        c.p.setPen(QPen(qc(j == 4 ? c.look.frame : c.look.grid_widget), 1));
        const double y = s.top() + s.height() * j / 8;
        c.p.drawLine(QPointF(s.left(), y), QPointF(s.right(), y));
    }
    c.p.setPen(QPen(qc(c.look.frame), 1));
    for (int i = 0; i < 50; ++i) {
        const double x = s.left() + s.width() * i / 50, y = s.center().y();
        c.p.drawLine(QPointF(x, y - 2 * c.z), QPointF(x, y + 2 * c.z));
    }
    const auto ypix = [&](double v) {
        return s.bottom() - (std::clamp(v, lo, hi) - lo) / (hi - lo) * s.height();
    };
    c.p.save();
    c.p.setClipRect(s);
    std::size_t k = 0;
    for (const auto &ch : chans) {
        std::size_t start = 0;
        if (trig && ch.size() > 2) { // the first rising crossing, so that the picture stands still
            for (std::size_t i = 1; i < ch.size(); ++i)
                if (ch[i - 1] < *trig && ch[i] >= *trig) {
                    start = i;
                    break;
                }
        }
        const std::size_t n = std::min(ch.size() - std::min(start, ch.size()), want);
        if (n >= 2) {
            QPainterPath path;
            for (std::size_t i = 0; i < n; ++i) {
                const QPointF pt(s.left() + s.width() * static_cast<double>(i) /
                                                static_cast<double>(want - 1),
                                 ypix(ch[start + i]));
                i == 0 ? path.moveTo(pt) : path.lineTo(pt);
            }
            c.p.setBrush(Qt::NoBrush);
            c.p.setPen(QPen(series_ink(c, k), normal, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            c.p.drawPath(path);
        }
        ++k;
    }
    c.p.restore();
    if (trig) { // the trigger level: a marker on the left edge
        const double y = ypix(*trig);
        c.p.setBrush(c.accent());
        c.p.setPen(Qt::NoPen);
        c.p.drawPolygon(QPolygonF{QPointF(s.left(), y - 4 * c.z), QPointF(s.left() + 7 * c.z, y),
                                  QPointF(s.left(), y + 4 * c.z)});
    }
    c.p.setFont(c.font(9));
    c.p.setPen(qc(c.look.weak));
    c.p.drawText(QRectF(s.left() + 10 * c.z, s.top() + 1, s.width() / 2, 14 * c.z),
                 Qt::AlignLeft | Qt::AlignVCenter, tick(hi));
    c.p.drawText(QRectF(s.left() + 10 * c.z, s.bottom() - 15 * c.z, s.width() / 2, 14 * c.z),
                 Qt::AlignLeft | Qt::AlignVCenter, tick(lo));
}

void draw_number(Ctx &c)
{
    frame(c);
    c.p.setBrush(qc(c.look.weak));
    c.p.setPen(Qt::NoPen);
    const double h = c.r.height() * 0.5;
    c.p.drawPolygon(QPolygonF{QPointF(c.r.left() + 4 * c.z, c.r.center().y()),
                              QPointF(c.r.left() + 4 * c.z + h * 0.6, c.r.center().y() - h / 2),
                              QPointF(c.r.left() + 4 * c.z + h * 0.6, c.r.center().y() + h / 2)});
    c.text(c.r.adjusted(4 * c.z, 0, -4 * c.z, 0), display_text(c),
           Qt::AlignVCenter | Qt::AlignRight, 12);
}

void draw_slider(Ctx &c)
{
    frame(c);
    const auto [lo, hi] = widget_range(c.n.attrs, 0, 1);
    const double t = std::clamp((c.num(lo) - lo) / (hi - lo), 0.0, 1.0);
    bool vertical = c.r.height() > c.r.width();
    if (const auto it = c.n.attrs.find("orient"); it != c.n.attrs.end())
        if (const auto *s = it->second.get_if<Symbol>())
            vertical = s->view() == "vertical"     ? true
                       : s->view() == "horizontal" ? false
                                                   : vertical;
    const double m = 6 * c.z, th = std::max(2.0, 3 * c.z); // margin and track thickness
    const QRectF in = c.r.adjusted(m, m, -m, -m);
    c.p.setPen(Qt::NoPen);
    QRectF track, fill, handle;
    const double hs = std::max(6.0, 8 * c.z);
    if (vertical) {
        track = QRectF(in.center().x() - th / 2, in.top(), th, in.height());
        const double y = in.bottom() - in.height() * t;
        fill = QRectF(track.left(), y, th, in.bottom() - y);
        handle = QRectF(in.center().x() - in.width() / 2, y - hs / 4, in.width(), hs / 2);
    } else {
        track = QRectF(in.left(), in.center().y() - th / 2, in.width(), th);
        const double x = in.left() + in.width() * t;
        fill = QRectF(in.left(), track.top(), x - in.left(), th);
        handle = QRectF(x - hs / 4, in.center().y() - in.height() / 2, hs / 2, in.height());
    }
    c.p.setBrush(qc(c.look.border));
    c.p.drawRect(track);
    c.p.setBrush(c.accent());
    c.p.drawRect(fill);
    c.p.setBrush(qc(c.look.node));
    c.p.setPen(QPen(qc(c.look.frame), normal));
    c.p.drawRect(handle);
}

void draw_knob(Ctx &c)
{
    frame(c);
    const auto [lo, hi] = widget_range(c.n.attrs, 0, 1);
    const double t = std::clamp((c.num(lo) - lo) / (hi - lo), 0.0, 1.0);
    const QPointF m = c.r.center();
    const double side = std::min(c.r.width(), c.r.height());
    const double rad = side * 0.32;
    // a 270 degree scale from 7:30 to 4:30, clockwise: ticks, the ring and the pointer
    c.p.setPen(QPen(qc(c.look.weak), thin));
    for (int i = 0; i <= 10; ++i) {
        const double ta = (225 - 270 * i / 10.0) * M_PI / 180;
        c.p.drawLine(QPointF(m.x() + std::cos(ta) * rad * 1.22, m.y() - std::sin(ta) * rad * 1.22),
                     QPointF(m.x() + std::cos(ta) * rad * 1.4, m.y() - std::sin(ta) * rad * 1.4));
    }
    c.p.setBrush(qc(c.look.node));
    c.p.setPen(QPen(qc(c.look.frame), heavy));
    c.p.drawEllipse(m, rad, rad);
    const double a = (225 - 270 * t) * M_PI / 180;
    c.p.setPen(QPen(c.accent(), heavy, Qt::SolidLine, Qt::RoundCap));
    c.p.drawLine(QPointF(m.x() + std::cos(a) * rad * 0.2, m.y() - std::sin(a) * rad * 0.2),
                 QPointF(m.x() + std::cos(a) * rad, m.y() - std::sin(a) * rad));
}

void draw_field(Ctx &c, const QString &s)
{
    frame(c);
    c.text(c.r.adjusted(4 * c.z, 0, -16 * c.z, 0), s, Qt::AlignVCenter | Qt::AlignLeft, 12);
}

void draw_menu(Ctx &c)
{
    const auto i = static_cast<std::size_t>(
        std::max<std::int64_t>(c.state ? c.state->as_i64().value_or(0) : 0, 0));
    draw_field(c, i < c.n.args.size() ? QString::fromStdString(to_string(c.n.args[i])) : QString());
    const QPointF m(c.r.right() - 9 * c.z, c.r.center().y());
    c.p.setBrush(qc(c.look.frame));
    c.p.setPen(Qt::NoPen);
    c.p.drawPolygon(QPolygonF{QPointF(m.x() - 4, m.y() - 2), QPointF(m.x() + 4, m.y() - 2),
                              QPointF(m.x(), m.y() + 3)});
}

void draw_radio(Ctx &c)
{
    frame(c);
    const std::size_t n = std::max<std::size_t>(c.n.args.size(), 1);
    const double row = (c.r.height() - 4 * c.z) / static_cast<double>(n);
    const std::size_t sel = static_cast<std::size_t>(
        std::max<std::int64_t>(c.state ? c.state->as_i64().value_or(0) : 0, 0));
    for (std::size_t i = 0; i < n; ++i) {
        const double y = c.r.top() + 2 * c.z + row * (static_cast<double>(i) + 0.5);
        const QPointF m(c.r.left() + 10 * c.z, y);
        c.p.setBrush(i == sel ? QBrush(c.accent()) : QBrush(Qt::NoBrush));
        c.p.setPen(QPen(qc(c.look.frame), normal));
        c.p.drawEllipse(m, 4 * c.z, 4 * c.z);
        c.text(QRectF(m.x() + 8 * c.z, y - row / 2, c.r.width() - 22 * c.z, row),
               i < c.n.args.size() ? QString::fromStdString(to_string(c.n.args[i])) : QString(),
               Qt::AlignVCenter | Qt::AlignLeft, 11);
    }
}

void draw_led(Ctx &c)
{
    const bool on = c.state && c.state->is_truthy();
    const Rgba col = widget_color(c.n.attrs, on ? Rgba{60, 210, 90} : Rgba{230, 60, 60});
    QColor fill = qc(col);
    if (!on)
        fill = fill.darker(300);
    c.p.setBrush(fill);
    c.p.setPen(QPen(qc(c.look.frame), normal));
    const double rad = std::min(c.r.width(), c.r.height()) * 0.38;
    c.p.drawEllipse(c.r.center(), rad, rad);
}

void draw_gauge(Ctx &c)
{
    frame(c, false);
    const auto [lo, hi] = widget_range(c.n.attrs, 0, 1);
    const double t = std::clamp((c.num(lo) - lo) / (hi - lo), 0.0, 1.0);
    const QPointF m(c.r.center().x(), c.r.bottom() - 18 * c.z);
    const double rad = std::min(c.r.width() / 2 - 8 * c.z, c.r.height() - 30 * c.z);
    c.p.setPen(QPen(qc(c.look.frame), heavy));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawArc(QRectF(m.x() - rad, m.y() - rad, 2 * rad, 2 * rad), 30 * 16, 120 * 16);
    c.p.setPen(QPen(qc(c.look.weak), thin));
    for (int i = 0; i <= 8; ++i) {
        const double ta = (150 - 120 * i / 8.0) * M_PI / 180;
        const double r2 = rad * (i % 4 == 0 ? 0.82 : 0.9);
        c.p.drawLine(QPointF(m.x() + std::cos(ta) * rad, m.y() - std::sin(ta) * rad),
                     QPointF(m.x() + std::cos(ta) * r2, m.y() - std::sin(ta) * r2));
    }
    const double a = (150 - 120 * t) * M_PI / 180;
    c.p.setPen(QPen(c.accent(), heavy, Qt::SolidLine, Qt::RoundCap));
    c.p.drawLine(m, QPointF(m.x() + std::cos(a) * rad * 0.95, m.y() - std::sin(a) * rad * 0.95));
    c.p.setBrush(qc(c.look.frame));
    c.p.setPen(Qt::NoPen);
    c.p.drawEllipse(m, 3 * c.z, 3 * c.z);
    c.p.setFont(c.font(9));
    c.p.setPen(qc(c.look.weak));
    c.p.drawText(QRectF(c.r.left() + 4 * c.z, c.r.bottom() - 16 * c.z, 40 * c.z, 14 * c.z),
                 Qt::AlignLeft | Qt::AlignVCenter, QString::number(lo, 'g', 4));
    c.p.drawText(QRectF(c.r.right() - 44 * c.z, c.r.bottom() - 16 * c.z, 40 * c.z, 14 * c.z),
                 Qt::AlignRight | Qt::AlignVCenter, QString::number(hi, 'g', 4));
    c.text(QRectF(c.r.left(), c.r.bottom() - 22 * c.z, c.r.width(), 18 * c.z), display_text(c));
}

void draw_bar(Ctx &c)
{
    frame(c);
    const auto [lo, hi] = widget_range(c.n.attrs, 0, 1);
    const double t = std::clamp((c.num(lo) - lo) / (hi - lo), 0.0, 1.0);
    const double in = 2 * c.z;
    const QRectF inner = c.r.adjusted(in, in, -in, -in);
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(c.accent());
    const bool horizontal = [&] {
        const auto it = c.n.attrs.find("orient");
        const auto *s = it == c.n.attrs.end() ? nullptr : it->second.get_if<Symbol>();
        return s && s->view() == "horizontal";
    }();
    if (horizontal)
        c.p.drawRect(QRectF(inner.left(), inner.top(), inner.width() * t, inner.height()));
    else
        c.p.drawRect(QRectF(inner.left(), inner.bottom() - inner.height() * t, inner.width(),
                            inner.height() * t));
}

QString tick(double v)
{
    return QString::number(v, 'g', 4);
}

/// The ticks of an axis: round steps, and how their labels are written.
struct AxisTicks
{
    std::vector<double> at;
    double scale = 1; // the labels are the values divided by it…
    QString prefix;   // …followed by it (k, M, G, m, µ, n)
    int decimals = 0; // the same for every label of the axis
};

/// At most about `count` ticks from `a` to `b`, at 1, 2 or 5 × 10^n.
AxisTicks axis_ticks(double a, double b, int count)
{
    AxisTicks t;
    const double span = b - a;
    if (!(span > 0) || !std::isfinite(span))
        return t;
    const double raw = span / std::max(1, count);
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    double step = mag;
    for (const double m : {1.0, 2.0, 5.0, 10.0})
        if (m * mag >= raw) {
            step = m * mag;
            break;
        }
    for (double v = std::ceil(a / step) * step; v <= b + step * 1e-9; v += step)
        t.at.push_back(std::fabs(v) < step * 1e-9 ? 0.0 : v);
    // an SI prefix by the size of the numbers, then the decimals the step needs
    const double big = std::max(std::fabs(a), std::fabs(b));
    struct Si
    {
        double scale;
        const char *prefix;
    };
    static constexpr Si si[] = {{1e9, "G"}, {1e6, "M"}, {1e3, "k"}};
    for (const Si &x : si)
        if (big >= 10 * x.scale) {
            t.scale = x.scale;
            t.prefix = QString::fromUtf8(x.prefix);
            break;
        }
    if (t.scale == 1 && big < 0.01 && big > 0) {
        static constexpr Si small[] = {{1e-3, "m"}, {1e-6, "\u00b5"}, {1e-9, "n"}};
        for (const Si &x : small)
            if (big >= x.scale) {
                t.scale = x.scale;
                t.prefix = QString::fromUtf8(x.prefix);
                break;
            }
    }
    t.decimals = std::clamp(static_cast<int>(-std::floor(std::log10(step / t.scale) + 1e-9)), 0, 6);
    return t;
}

QString tick_label(double v, const AxisTicks &t)
{
    QString s = QString::number(v / t.scale, 'f', t.decimals);
    if (s.startsWith(QLatin1Char('-')))
        s.replace(0, 1, QString::fromUtf8("\u2212"));
    if (v == 0)
        return QStringLiteral("0");
    return s + t.prefix;
}

// The points of a series on the screen, at most two a pixel column: its lowest and its highest
// in the order they came (a column's samples beyond those draw nothing the eye can tell).
template <class ToScreen>
std::vector<QPointF> column_extremes(const std::vector<std::pair<double, double>> &s,
                                     ToScreen to_screen)
{
    std::vector<QPointF> out;
    out.reserve(std::min<std::size_t>(s.size(), 4096));
    bool open = false;
    double col = 0;
    QPointF lo, hi;
    const auto close = [&] {
        if (!open)
            return;
        const bool lo_first = lo.x() <= hi.x();
        out.push_back(lo_first ? lo : hi);
        if (lo != hi)
            out.push_back(lo_first ? hi : lo);
    };
    for (const auto &[x, y] : s) {
        const QPointF pt = to_screen(x, y);
        if (!std::isfinite(pt.x()) || !std::isfinite(pt.y()))
            continue;
        const double c = std::floor(pt.x());
        if (!open || c != col) {
            close();
            open = true;
            col = c;
            lo = hi = pt;
            continue;
        }
        if (pt.y() < lo.y())
            lo = pt;
        if (pt.y() > hi.y())
            hi = pt;
    }
    close();
    return out;
}

// Axes with value labels, a grid, and the series; `time_axis`: the x axis counts seconds back
// from now (a strip chart), else it shows the x range.
void draw_lines(Ctx &c, const std::vector<std::vector<std::pair<double, double>>> &series,
                std::optional<double> lo, std::optional<double> hi, bool time_axis = false)
{
    frame(c);
    double x0 = 1e300, x1 = -1e300, y0 = lo.value_or(1e300), y1 = hi.value_or(-1e300);
    for (const auto &s : series)
        for (const auto &[x, y] : s) {
            x0 = std::min(x0, x), x1 = std::max(x1, x);
            if (!lo)
                y0 = std::min(y0, y);
            if (!hi)
                y1 = std::max(y1, y);
        }
    if (x1 < x0)
        x0 = 0, x1 = 1;
    if (x1 <= x0)
        x1 = x0 + 1;
    if (y1 < y0)
        y0 = 0, y1 = 1;
    if (y1 <= y0)
        y1 = y0 + 1;
    const double latest = x1; // the newest sample: the times of a chart count back from it
    // where the user zoomed or panned to (X-37); not in a picture of a file (no state there)
    const std::optional<PlotRange> chosen = c.state ? plot_range(c.n.id) : std::nullopt;
    if (chosen)
        x0 = chosen->x0, x1 = chosen->x1, y0 = chosen->y0, y1 = chosen->y1;
    // The labels take a column of a fixed width (seven characters of the monospace font) and a
    // line under the axis: the area of the plot does not move while it is zoomed (owner,
    // 2026-12-04). The grid follows round steps (1, 2, 5 × 10^n), every label of an axis has as
    // many decimals as its step needs, large and small numbers get an SI prefix.
    const double fs = 10;
    QFontMetricsF fm(c.font(fs));
    const double lw = fm.horizontalAdvance(QStringLiteral("-000.0k")) + 8 * c.z;
    const QRectF plot(c.r.left() + lw, c.r.top() + 8 * c.z,
                      std::max(1.0, c.r.width() - lw - 10 * c.z),
                      std::max(1.0, c.r.height() - 14 * c.z - fm.height()));
    const double tx0 = time_axis ? x0 - latest : x0, tx1 = time_axis ? x1 - latest : x1;
    const AxisTicks yt =
        axis_ticks(y0, y1, std::max(2, static_cast<int>(plot.height() / (24 * c.z))));
    const AxisTicks xt = axis_ticks(
        tx0, tx1,
        std::max(2,
                 static_cast<int>(plot.width() /
                                  (fm.horizontalAdvance(QStringLiteral("-000.0k")) + 10 * c.z))));
    const auto px = [&](double v) { return plot.left() + (v - tx0) / (tx1 - tx0) * plot.width(); };
    const auto py = [&](double v) { return plot.bottom() - (v - y0) / (y1 - y0) * plot.height(); };
    c.p.setPen(QPen(qc(c.look.grid_widget), thin)); // the grid, at the ticks
    for (const double v : yt.at)
        c.p.drawLine(QPointF(plot.left(), py(v)), QPointF(plot.right(), py(v)));
    for (const double v : xt.at)
        c.p.drawLine(QPointF(px(v), plot.top()), QPointF(px(v), plot.bottom()));
    c.p.setPen(QPen(qc(c.look.frame), heavy)); // the axes
    c.p.drawLine(plot.bottomLeft(), plot.bottomRight());
    c.p.drawLine(plot.bottomLeft(), plot.topLeft());
    c.p.setFont(c.font(fs));
    c.p.setPen(qc(c.look.weak));
    const double ly = fm.height();
    for (const double v : yt.at) // a label at every line, right-aligned in its column
        c.p.drawText(QRectF(c.r.left() + 2 * c.z, py(v) - ly / 2, lw - 6 * c.z, ly),
                     Qt::AlignRight | Qt::AlignVCenter, tick_label(v, yt));
    const double cell = fm.horizontalAdvance(QStringLiteral("-000.0k"));
    for (std::size_t i = 0; i < xt.at.size(); ++i) {
        const double v = xt.at[i];
        QString text = tick_label(v, xt);
        if (time_axis && i + 1 == xt.at.size())
            text += QStringLiteral(" s"); // the unit, once, at the newest end
        const double w = std::max(cell, fm.horizontalAdvance(text));
        // centred under its line, pushed inside the frame at the ends
        const double left =
            std::clamp(px(v) - w / 2, plot.left() - lw / 2, c.r.right() - w - 2 * c.z);
        c.p.drawText(QRectF(left, plot.bottom() + 2 * c.z, w, ly), Qt::AlignCenter, text);
    }
    if (c.state)
        note_plot_frame(c.n.id, c.p.device(), PlotFrame{plot, PlotRange{x0, x1, y0, y1}});
    if (const auto band =
            c.state ? plot_band(c.n.id, c.p.device()) : std::nullopt) { // the frame drawn
        QColor fill = c.accent();
        fill.setAlphaF(0.15f);
        c.p.setBrush(fill);
        c.p.setPen(QPen(c.accent(), thin, Qt::DashLine));
        c.p.drawRect(band->intersected(plot));
    }
    c.p.save();
    c.p.setClipRect(plot.adjusted(-1, -1, 1, 1));
    std::size_t k = 0;
    for (const auto &s : series) {
        if (s.empty()) {
            ++k;
            continue;
        }
        // not pressed onto the edges: a value off the scale leaves the plot (the clip cuts it)
        // instead of drawing a level line that is not there (owner, 2026-12-04)
        const auto pts = column_extremes(s, [&](double x, double y) {
            return QPointF(plot.left() + (x - x0) / (x1 - x0) * plot.width(),
                           plot.bottom() - (y - y0) / (y1 - y0) * plot.height());
        });
        // Separate segments, not one path: a wide antialiased path of dense data is stroked
        // as a whole (its joins, then a fill of an outline crossing itself), 50..400 ms a frame
        // at a few thousand points; the segments take ~2 ms and look the same. Round caps
        // close the joins where the points are sparse; dense, a column apart, flat ones do.
        std::vector<QLineF> segs;
        segs.reserve(pts.size());
        for (std::size_t i = 1; i < pts.size(); ++i)
            segs.emplace_back(pts[i - 1], pts[i]);
        const bool dense = static_cast<double>(pts.size()) > plot.width();
        c.p.setBrush(Qt::NoBrush);
        c.p.setPen(QPen(series_ink(c, k), normal, Qt::SolidLine, dense ? Qt::FlatCap : Qt::RoundCap,
                        Qt::RoundJoin));
        if (pts.size() == 1)
            c.p.drawPoint(pts.front());
        else
            c.p.drawLines(segs.data(), static_cast<int>(segs.size()));
        ++k;
    }
    c.p.restore();
    // a legend for more than one series: a short line and its number, top right
    if (series.size() > 1) {
        double x = plot.right() - 6 * c.z;
        for (std::size_t i = series.size(); i-- > 0;) {
            const QString n = QString::number(i + 1);
            x -= fm.horizontalAdvance(n);
            c.p.setPen(qc(c.look.weak));
            c.p.drawText(QPointF(x, plot.top() + fm.ascent() + 2 * c.z), n);
            x -= 16 * c.z;
            c.p.setPen(QPen(series_ink(c, i), normal));
            c.p.drawLine(QPointF(x, plot.top() + fm.ascent() / 2 + 2 * c.z),
                         QPointF(x + 12 * c.z, plot.top() + fm.ascent() / 2 + 2 * c.z));
            x -= 8 * c.z;
        }
    }
}

std::vector<std::pair<double, double>> pairs(const Value &xs, const Value &ys)
{
    const auto x = numbers(xs), y = numbers(ys);
    std::vector<std::pair<double, double>> out;
    for (std::size_t i = 0; i < std::min(x.size(), y.size()); ++i)
        out.emplace_back(x[i], y[i]);
    return out;
}

void draw_chart(Ctx &c)
{
    std::vector<std::vector<std::pair<double, double>>> series;
    if (const auto *l = list_of(c.state))
        for (const Value &s : *l)
            if (const auto *p = s.get_if<ListPtr>(); p && (*p)->size() == 2)
                series.push_back(pairs((**p)[0], (**p)[1]));
    const auto lo = c.n.attrs.contains("min") ? c.n.attrs.at("min").as_f64() : std::nullopt;
    const auto hi = c.n.attrs.contains("max") ? c.n.attrs.at("max").as_f64() : std::nullopt;
    draw_lines(c, series, lo, hi, c.n.widget && *c.n.widget == "chart");
}

void draw_xy(Ctx &c)
{
    std::vector<std::vector<std::pair<double, double>>> series;
    if (const auto *l = list_of(c.state); l && l->size() == 2)
        series.push_back(pairs((*l)[0], (*l)[1]));
    draw_lines(c, series, std::nullopt, std::nullopt);
}

void draw_histogram(Ctx &c)
{
    frame(c);
    const auto *l = list_of(c.state);
    if (!l || l->size() != 3)
        return;
    const auto counts = numbers((*l)[2]);
    if (counts.empty())
        return;
    const double lo = (*l)[0].as_f64().value_or(0), hi = (*l)[1].as_f64().value_or(1);
    const double mx = std::max(*std::max_element(counts.begin(), counts.end()), 1.0);
    QFontMetricsF fm(c.font(10));
    const double lw = fm.horizontalAdvance(tick(mx)) + 10 * c.z;
    const QRectF plot(c.r.left() + lw, c.r.top() + 8 * c.z,
                      std::max(1.0, c.r.width() - lw - 8 * c.z),
                      std::max(1.0, c.r.height() - 16 * c.z - fm.height()));
    const double w = plot.width() / static_cast<double>(counts.size());
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(series_ink(c, 0));
    for (std::size_t i = 0; i < counts.size(); ++i) {
        const double h = counts[i] / mx * plot.height();
        c.p.drawRect(
            QRectF(plot.left() + w * static_cast<double>(i) + 1, plot.bottom() - h, w - 2, h));
    }
    c.p.setPen(QPen(qc(c.look.frame), heavy)); // the axes
    c.p.drawLine(plot.bottomLeft(), plot.bottomRight());
    c.p.drawLine(plot.bottomLeft(), plot.topLeft());
    c.p.setFont(c.font(10));
    c.p.setPen(qc(c.look.weak));
    c.p.drawText(
        QRectF(c.r.left() + 2 * c.z, plot.top() - fm.height() / 2, lw - 8 * c.z, fm.height()),
        Qt::AlignRight | Qt::AlignVCenter, tick(mx));
    c.p.drawText(
        QRectF(c.r.left() + 2 * c.z, plot.bottom() - fm.height() / 2, lw - 8 * c.z, fm.height()),
        Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("0"));
    c.p.drawText(QRectF(plot.left(), plot.bottom() + 3 * c.z, plot.width() / 2, fm.height()),
                 Qt::AlignLeft | Qt::AlignVCenter, tick(lo));
    c.p.drawText(QRectF(plot.center().x(), plot.bottom() + 3 * c.z, plot.width() / 2, fm.height()),
                 Qt::AlignRight | Qt::AlignVCenter, tick(hi));
}

/// `text` broken into lines no wider than `width` px in `font`: at spaces where it can, inside a
/// word where it must; a newline in the text starts a line too.
std::vector<QString> wrap_text(const QString &text, const QFont &font, double width)
{
    std::vector<QString> out;
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    for (const QString &para : text.split(QLatin1Char('\n'))) {
        if (para.isEmpty()) {
            out.emplace_back();
            continue;
        }
        QTextLayout layout(para, font);
        layout.setTextOption(option);
        layout.beginLayout();
        for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(std::max(1.0, width));
            QString piece = para.mid(line.textStart(), line.textLength());
            while (piece.endsWith(QLatin1Char(' ')) && piece.size() > 1)
                piece.chop(1); // the space it broke at
            out.push_back(std::move(piece));
        }
        layout.endLayout();
    }
    return out;
}

void draw_lines_of_text(Ctx &c, const std::vector<QString> &entries, bool wrap)
{
    frame(c);
    std::vector<QString> wrapped;
    if (wrap) { // the scroll and the bar count the lines as shown
        const QFont font = c.font(10.5);
        for (const QString &e : entries)
            for (QString &l : wrap_text(e, font, c.r.width() - 12))
                wrapped.push_back(std::move(l));
    }
    const std::vector<QString> &lines = wrap ? wrapped : entries;
    const double lh = 14 * c.z;
    const int fit = std::max(1, static_cast<int>((c.r.height() - 4) / lh));
    const int n = static_cast<int>(lines.size());
    // scrolled up by the wheel (0: the newest at the bottom, following what comes); never past
    // the oldest line
    if (c.state)
        limit_text_scroll(c.n.id, std::max(0, n - fit));
    const int up = c.state ? text_scroll(c.n.id) : 0;
    const int first = std::max(0, n - fit - up);
    const int last = std::min(n, first + fit);
    for (int i = first; i < last; ++i) {
        const double y = c.r.top() + 2 + (i - first) * lh;
        c.text(QRectF(c.r.left() + 4, y, c.r.width() - 12, lh), lines[static_cast<std::size_t>(i)],
               Qt::AlignVCenter | Qt::AlignLeft, 10.5);
    }
    if (n > fit) { // a thin bar: where the lines shown are among all of them
        const double track = c.r.height() - 4;
        const double h = std::max(8.0, track * fit / n);
        const double y = c.r.top() + 2 + (track - h) * first / std::max(1, n - fit);
        c.p.setPen(Qt::NoPen);
        QColor bar = qc(c.look.weak);
        bar.setAlphaF(0.6f);
        c.p.setBrush(bar);
        c.p.drawRect(QRectF(c.r.right() - 4, y, 2.5, h));
    }
}

void draw_table(Ctx &c)
{
    std::vector<QString> rows;
    if (const auto *l = list_of(c.state))
        for (const Value &v : *l)
            rows.push_back(QString::fromStdString(to_string(v)));
    else if (c.state) {
        for (double x : numbers(*c.state))
            rows.push_back(QString::number(x));
        if (rows.empty() && *c.state != Value::bang())
            rows.push_back(QString::fromStdString(to_string(*c.state)));
    }
    draw_lines_of_text(c, rows, false);
}

void draw_textlog(Ctx &c)
{
    std::vector<QString> rows;
    if (const auto *l = list_of(c.state))
        for (const Value &v : *l)
            rows.push_back(QString::fromStdString(to_string(v)));
    draw_lines_of_text(c, rows, true);
}

/// The text of a note: `@text`, else the arguments joined by spaces.
QString note_text(const NodeView &n)
{
    return QString::fromStdString(note_markdown(n));
}

/// The colour a note's `@tone` names on this theme.
QColor tone_color(const NodeView &n, const Look &look)
{
    const std::string tone = note_tone(n);
    return qc(tone == "weak" ? look.weak : tone == "dim" ? look.dim : look.text);
}

} // namespace

QString note_display_markdown(const QString &markdown)
{
    QString out;
    bool fenced = false;
    const QStringList lines = markdown.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        const QString &l = lines[i];
        if (l.trimmed().startsWith(QStringLiteral("```")))
            fenced = !fenced;
        out += l;
        if (i + 1 < lines.size())
            out += (fenced || l.trimmed().isEmpty() || l.endsWith(QStringLiteral("  ")))
                       ? QStringLiteral("\n")
                       : QStringLiteral("  \n");
    }
    return out;
}

double note_heading_px(int level, double base)
{
    static const double scale[] = {1.0, 3.0, 2.0, 4.0 / 3.0}; // paragraph, #, ##, ###
    return base * scale[level >= 1 && level <= 3 ? level : 0];
}

QFont note_font(double px)
{
    QFont f(QStringLiteral("monospace"));
    f.setStyleHint(QFont::Monospace);
    f.setPixelSize(std::max(6, static_cast<int>(px)));
    return f;
}

void style_note_headings(QTextDocument &doc, double base)
{
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) {
        const int level = b.blockFormat().headingLevel();
        if (level == 0)
            continue;
        const auto sized = [&](QTextCharFormat f) {
            f.clearProperty(QTextFormat::FontSizeAdjustment); // Markdown's relative size
            f.setProperty(QTextFormat::FontPixelSize,
                          std::max(6, static_cast<int>(note_heading_px(level, base))));
            f.setFontWeight(QFont::Normal);
            return f;
        };
        struct Run
        {
            int from, length;
            QTextCharFormat format;
        };
        std::vector<Run> runs;
        for (auto it = b.begin(); !it.atEnd(); ++it)
            runs.push_back(
                {it.fragment().position(), it.fragment().length(), it.fragment().charFormat()});
        QTextCursor c(b);
        c.setBlockCharFormat(sized(b.charFormat()));
        for (const Run &r : runs) {
            c.setPosition(r.from);
            c.setPosition(r.from + r.length, QTextCursor::KeepAnchor);
            c.setCharFormat(sized(r.format));
        }
    }
}

namespace {

/// The Markdown of a note laid out for a width and a font size; a small cache: parsing Markdown on
/// every repaint would be wasteful.
QTextDocument *note_document(const QString &text, int w, int px)
{
    static std::map<std::tuple<QString, int, int>, std::unique_ptr<QTextDocument>> cache;
    const auto key = std::make_tuple(text, w, px);
    auto it = cache.find(key);
    if (it == cache.end()) {
        if (cache.size() > 64)
            cache.clear();
        auto doc = std::make_unique<QTextDocument>();
        doc->setDefaultFont(note_font(px));
        doc->setMarkdown(note_display_markdown(text));
        style_note_headings(*doc, px);
        doc->setTextWidth(w);
        doc->setDocumentMargin(0);
        it = cache.emplace(key, std::move(doc)).first;
    }
    return it->second.get();
}

/// Draws `text` into `in`, clipped, in the colour `ink`.
void draw_note_body(QPainter &p, const QRectF &in, const QString &text, const QColor &ink,
                    const QColor &link, double z)
{
    if (text.isEmpty() || in.width() < 4 || in.height() < 4)
        return;
    QTextDocument *doc = note_document(text, static_cast<int>(in.width()),
                                       std::max(6, static_cast<int>(note_px * z)));
    p.save();
    p.setClipRect(in);
    p.translate(in.topLeft());
    QAbstractTextDocumentLayout::PaintContext ctx;
    ctx.palette.setColor(QPalette::Text, ink);
    ctx.palette.setColor(QPalette::Link, link);
    ctx.clip = QRectF(0, 0, in.width(), in.height());
    doc->documentLayout()->draw(&p, ctx);
    p.restore();
}

/// A Markdown note: the rendered text, clipped to its rectangle (it never spills over the
/// neighbours; the canvas also draws notes before every other object). In edit mode a dashed
/// frame over a light fill shows where it is; in run mode nothing but the text.
void draw_note(Ctx &c)
{
    if (!c.locked) {
        QColor fill = qc(c.look.node);
        fill.setAlpha(110);
        c.p.setBrush(fill);
        QPen pen(qc(c.look.frame), heavy);
        pen.setStyle(Qt::DashLine);
        c.p.setPen(pen);
        c.p.drawRect(c.r);
    }
    draw_note_body(c.p, c.r.adjusted(14 * c.z, 12 * c.z, -14 * c.z, -12 * c.z), note_text(c.n),
                   tone_color(c.n, c.look), qc(c.look.selection), c.z);
}

void draw_logic(Ctx &c)
{
    frame(c);
    const auto *d = c.state ? c.state->get_if<DictPtr>() : nullptr;
    if (!d)
        return;
    const auto rows_it = (*d)->find(Symbol::intern("rows"));
    const auto chan_it = (*d)->find(Symbol::intern("channels"));
    if (rows_it == (*d)->end())
        return;
    const auto *rows = rows_it->second.get_if<ListPtr>();
    if (!rows || (*rows)->empty())
        return;
    const QRectF plot = c.r.adjusted(40 * c.z, 4 * c.z, -4 * c.z, -4 * c.z);
    const double rh = plot.height() / static_cast<double>((*rows)->size());
    for (std::size_t ch = 0; ch < (*rows)->size(); ++ch) {
        const auto *arr = (**rows)[ch].get_if<Array>();
        const auto *bytes = arr ? std::get_if<std::vector<std::uint8_t>>(&arr->data()) : nullptr;
        const double y0 = plot.top() + rh * static_cast<double>(ch);
        if (chan_it != (*d)->end())
            if (const auto *names = chan_it->second.get_if<ListPtr>();
                names && ch < (*names)->size())
                c.text(QRectF(c.r.left() + 2, y0, 36 * c.z, rh),
                       QString::fromStdString(to_string((**names)[ch])),
                       Qt::AlignVCenter | Qt::AlignLeft, 10);
        if (!bytes || bytes->empty())
            continue;
        const double cw = plot.width() / static_cast<double>(bytes->size());
        c.p.setPen(QPen(series_ink(c, ch), normal));
        for (std::size_t i = 0; i < bytes->size(); ++i) {
            const double x = plot.left() + cw * static_cast<double>(i);
            const double hi_y = y0 + rh * 0.2, lo_y = y0 + rh * 0.8;
            const std::uint8_t b = (*bytes)[i];
            if (b == 2) {
                c.p.drawLine(QPointF(x, hi_y), QPointF(x, lo_y)); // toggling: a vertical hatch
            } else {
                const double y = b ? hi_y : lo_y;
                c.p.drawLine(QPointF(x, y), QPointF(x + cw, y));
            }
        }
    }
}

} // namespace

namespace {

const Value *dict_get(const Value &v, const char *key)
{
    const DictPtr *d = v.get_if<DictPtr>();
    if (!d || !*d)
        return nullptr;
    const auto it = (*d)->find(Symbol::intern(key));
    return it == (*d)->end() ? nullptr : &it->second;
}

/// The region of the frame the JPEG of the state shows (`view`), else the whole frame.
FrameRect shown_region(const Value &state, double fw, double fh)
{
    if (const Value *v = dict_get(state, "view"))
        if (const ListPtr *l = v->get_if<ListPtr>(); l && *l && (*l)->size() == 4) {
            const auto &x = **l;
            return {x[0].as_f64().value_or(0), x[1].as_f64().value_or(0),
                    x[2].as_f64().value_or(fw), x[3].as_f64().value_or(fh)};
        }
    return {0, 0, fw, fh};
}

void draw_video(Ctx &c, const VideoOverlay *o)
{
    c.p.setBrush(QColor(0, 0, 0));
    c.p.setPen(Qt::NoPen);
    c.p.drawRect(c.r);
    const auto fs = c.state ? frame_size(*c.state) : std::nullopt;
    if (!fs) {
        frame(c, false);
        c.text(c.r, QStringLiteral("video"));
        return;
    }
    const auto [fw, fh] = *fs;
    const VideoView view = o ? o->view : VideoView{};
    const Rect widget{static_cast<float>(c.r.x()), static_cast<float>(c.r.y()),
                      static_cast<float>(c.r.width()), static_cast<float>(c.r.height())};
    const Rect f = VideoView::fit(widget, fw, fh);
    const QRectF fq(f.x, f.y, f.w, f.h);
    const FrameRect v = view.visible(fw, fh);
    // frame pixels -> screen, through the local view (the JPEG may lag behind it)
    const auto sx = [&](double x) { return f.x + (x - v.x) / v.w * f.w; };
    const auto sy = [&](double y) { return f.y + (y - v.y) / v.h * f.h; };
    const QImage img = video_image(*c.state);
    c.p.save();
    c.p.setClipRect(fq);
    if (!img.isNull()) {
        const FrameRect s = shown_region(*c.state, fw, fh);
        c.p.setRenderHint(QPainter::SmoothPixmapTransform, view.zoom < 4);
        c.p.drawImage(QRectF(QPointF(sx(s.x), sy(s.y)), QPointF(sx(s.x + s.w), sy(s.y + s.h))),
                      img);
    }
    if (view.zoom >= 8) { // the pixel grid
        QColor g(128, 128, 128, 90);
        c.p.setPen(QPen(g, 1));
        for (double x = std::ceil(v.x); x <= v.x + v.w; x += 1)
            c.p.drawLine(QPointF(sx(x), f.y), QPointF(sx(x), f.y + f.h));
        for (double y = std::ceil(v.y); y <= v.y + v.h; y += 1)
            c.p.drawLine(QPointF(f.x, sy(y)), QPointF(f.x + f.w, sy(y)));
    }
    if (o && o->roi) {
        const FrameRect r = *o->roi;
        c.p.setBrush(Qt::NoBrush);
        c.p.setPen(QPen(c.accent(), normal));
        c.p.drawRect(QRectF(QPointF(sx(r.x), sy(r.y)), QPointF(sx(r.x + r.w), sy(r.y + r.h))));
    }
    c.p.restore();
    if (o && o->cursor) { // the inspector label beside the pointer, inside the widget
        const std::string label = probe_label(*c.state);
        if (!label.empty()) {
            const QString t = QString::fromStdString(label);
            const QFont font = c.font(10);
            const QFontMetricsF m(font);
            QRectF box(QPointF(o->cursor->x + 12, o->cursor->y + 12),
                       QSizeF(m.horizontalAdvance(t) + 8, m.height() + 4));
            if (box.right() > c.r.right())
                box.moveRight(o->cursor->x - 4);
            if (box.bottom() > c.r.bottom())
                box.moveBottom(o->cursor->y - 4);
            c.p.setBrush(QColor(0, 0, 0, 190));
            c.p.setPen(Qt::NoPen);
            c.p.drawRect(box);
            c.p.setFont(font);
            c.p.setPen(QColor(255, 255, 255));
            c.p.drawText(box, Qt::AlignCenter, t);
        }
    }
    frame(c, false);
}

} // namespace

QImage video_image(const Value &state)
{
    const Value *jpeg = dict_get(state, "jpeg");
    const BytesPtr *b = jpeg ? jpeg->get_if<BytesPtr>() : nullptr;
    if (!b || !*b || (*b)->empty())
        return {};
    // the key: the hash of the frame bytes and the region it shows
    std::size_t key = std::hash<std::string_view>{}(
        std::string_view(reinterpret_cast<const char *>((*b)->data()), (*b)->size()));
    if (const Value *v = dict_get(state, "view"))
        key ^= std::hash<std::string>{}(to_string(*v)) + 0x9e3779b97f4a7c15ULL + (key << 6);
    static std::vector<std::pair<std::size_t, QImage>> cache; // the newest last; a few entries
    for (auto it = cache.begin(); it != cache.end(); ++it)
        if (it->first == key) {
            auto hit = *it;
            cache.erase(it);
            cache.push_back(hit);
            return hit.second;
        }
    QImage img;
    img.loadFromData((*b)->data(), static_cast<int>((*b)->size()), "JPEG");
    cache.emplace_back(key, img);
    if (cache.size() > 8)
        cache.erase(cache.begin());
    return img;
}

void draw_widget(QPainter &p, const NodeView &n, const QRectF &rect, const Value *state,
                 const Look &look, double zoom, double flash, const VideoOverlay *video,
                 bool locked, bool wired)
{
    Ctx c{p, n, rect, state, look, zoom, flash, locked};
    p.save();
    const std::string &k = n.widget.value_or("");
    if (k == "button")
        draw_button(c);
    else if (k == "message")
        draw_message(c);
    else if (k == "scope")
        draw_scope(c);
    else if (k == "toggle")
        draw_toggle(c);
    else if (k == "valve")
        draw_valve(c);
    else if (k == "number")
        draw_number(c);
    else if (k == "slider")
        draw_slider(c);
    else if (k == "knob")
        draw_knob(c);
    else if (k == "textedit")
        draw_field(c, state && state->get_if<StringPtr>()
                          ? QString::fromStdString(**state->get_if<StringPtr>())
                          : QString());
    else if (k == "menu")
        draw_menu(c);
    else if (k == "radio")
        draw_radio(c);
    else if (k == "display") {
        frame(c);
        c.text(c.r.adjusted(4 * zoom, 0, -4 * zoom, 0), display_text(c),
               Qt::AlignVCenter | Qt::AlignLeft, 14);
    } else if (k == "led")
        draw_led(c);
    else if (k == "gauge")
        draw_gauge(c);
    else if (k == "bar")
        draw_bar(c);
    else if (k == "chart" || k == "plot")
        k == "chart" ? draw_chart(c) : draw_xy(c);
    else if (k == "xy")
        draw_xy(c);
    else if (k == "histogram")
        draw_histogram(c);
    else if (k == "table")
        draw_table(c);
    else if (k == "textlog")
        draw_textlog(c);
    else if (k == "logic")
        draw_logic(c);
    else if (k == "note")
        draw_note(c);
    else if (k == "video")
        draw_video(c, video);
    else {
        frame(c); // unknown kinds: a frame with the name
        c.text(c.r, QString::fromStdString(k));
    }
    if (const auto it = n.attrs.find("label"); it != n.attrs.end()) {
        p.setFont(c.font(10));
        p.setPen(qc(look.weak));
        const double dx = wired && !n.ports.inlets.empty() ? static_cast<double>(port_w) * zoom : 0;
        p.drawText(QPointF(rect.left() + dx, rect.top() - 3 * zoom),
                   QString::fromStdString(to_string(it->second)));
    }
    p.restore();
}

} // namespace hy::editor_widgets

namespace hy::editor_widgets {

double FlashTracker::level(std::uint64_t id, const Value *state)
{
    const auto v = state ? state->as_i64() : std::nullopt;
    if (!v)
        return 0;
    Entry &e = entries_[id];
    if (e.seen && *v != e.last) {
        e.since.start();
        e.lit = true;
    }
    e.seen = true;
    e.last = *v;
    if (!e.lit)
        return 0;
    const double t = 1.0 - static_cast<double>(e.since.elapsed()) / 250.0;
    if (t <= 0) {
        e.lit = false;
        return 0;
    }
    active_ = true;
    return t;
}

void draw_note_text(QPainter &p, const NodeView &n, const QRectF &rect, const Look &look,
                    double zoom)
{
    draw_note_body(
        p,
        rect.adjusted(note_pad_x * zoom, note_pad_y * zoom, -note_pad_x * zoom, -note_pad_y * zoom),
        QString::fromStdString(note_markdown(n)), tone_color(n, look), qc(look.selection), zoom);
}

double note_text_height(const QString &markdown, double width)
{
    if (markdown.trimmed().isEmpty())
        return note_line_height_units();
    QTextDocument *doc =
        note_document(markdown, static_cast<int>(std::max(4.0, width - 2 * note_pad_x)),
                      static_cast<int>(note_px));
    return doc->size().height() + 2 * note_pad_y;
}

QColor note_tone_color(const std::string &tone, const Look &look)
{
    return qc(tone == "weak" ? look.weak : tone == "dim" ? look.dim : look.text);
}

} // namespace hy::editor_widgets
