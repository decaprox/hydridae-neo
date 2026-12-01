#include "hy/editor_widgets/widgets_draw.hpp"

#include <algorithm>
#include <cmath>

#include <QPainterPath>

#include "hy/editor_core/widgets_model.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

const QColor series_colors[6] = {QColor(70, 180, 170), QColor(230, 140, 70), QColor(150, 120, 230),
                                 QColor(230, 190, 60), QColor(220, 80, 110), QColor(110, 190, 90)};

namespace {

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
    QColor accent() const { return qc(look.accent); }
};

void frame(Ctx &c, bool fill = true)
{
    c.p.setBrush(fill ? QBrush(qc(c.look.node)) : QBrush(Qt::NoBrush));
    c.p.setPen(QPen(qc(c.look.frame), 1));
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

void draw_button(Ctx &c)
{
    frame(c);
    c.p.setBrush(Qt::NoBrush);
    c.p.setPen(QPen(qc(c.look.frame), 1));
    c.p.drawEllipse(c.r.center(), c.r.width() * 0.28, c.r.height() * 0.28);
}

void draw_toggle(Ctx &c)
{
    frame(c);
    if (c.state && c.state->is_truthy()) {
        c.p.setPen(QPen(c.accent(), 2 * c.z));
        const QRectF in = c.r.adjusted(c.r.width() * 0.22, c.r.height() * 0.22, -c.r.width() * 0.22,
                                       -c.r.height() * 0.22);
        c.p.drawLine(in.topLeft(), in.bottomRight());
        c.p.drawLine(in.topRight(), in.bottomLeft());
    }
}

void draw_number(Ctx &c)
{
    frame(c);
    c.text(c.r.adjusted(4 * c.z, 0, -4 * c.z, 0), display_text(c),
           Qt::AlignVCenter | Qt::AlignRight, 12);
}

void draw_slider(Ctx &c)
{
    frame(c);
    const auto [lo, hi] = widget_range(c.n.attrs, 0, 1);
    const double t = std::clamp((c.num(lo) - lo) / (hi - lo), 0.0, 1.0);
    const double in = 2 * c.z;
    const QRectF inner = c.r.adjusted(in, in, -in, -in);
    bool vertical = c.r.height() > c.r.width();
    if (const auto it = c.n.attrs.find("orient"); it != c.n.attrs.end())
        if (const auto *s = it->second.get_if<Symbol>())
            vertical = s->view() == "vertical"     ? true
                       : s->view() == "horizontal" ? false
                                                   : vertical;
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(c.accent());
    if (vertical)
        c.p.drawRect(QRectF(inner.left(), inner.bottom() - inner.height() * t, inner.width(),
                            inner.height() * t));
    else
        c.p.drawRect(QRectF(inner.left(), inner.top(), inner.width() * t, inner.height()));
}

void draw_knob(Ctx &c)
{
    const auto [lo, hi] = widget_range(c.n.attrs, 0, 1);
    const double t = std::clamp((c.num(lo) - lo) / (hi - lo), 0.0, 1.0);
    const QPointF m = c.r.center();
    const double rad = std::min(c.r.width(), c.r.height()) * 0.4;
    c.p.setBrush(qc(c.look.node));
    c.p.setPen(QPen(qc(c.look.frame), 1));
    c.p.drawEllipse(m, rad, rad);
    // a 270 degree scale from 7:30 to 4:30, clockwise
    const double a = (225 - 270 * t) * M_PI / 180;
    c.p.setPen(QPen(c.accent(), 2 * c.z));
    c.p.drawLine(m, QPointF(m.x() + std::cos(a) * rad, m.y() - std::sin(a) * rad));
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
        c.p.setPen(QPen(qc(c.look.frame), 1));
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
    c.p.setPen(QPen(qc(c.look.frame), 1));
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
    c.p.setPen(QPen(qc(c.look.frame), 1));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawArc(QRectF(m.x() - rad, m.y() - rad, 2 * rad, 2 * rad), 30 * 16, 120 * 16);
    const double a = (150 - 120 * t) * M_PI / 180;
    c.p.setPen(QPen(c.accent(), 2 * c.z));
    c.p.drawLine(m, QPointF(m.x() + std::cos(a) * rad, m.y() - std::sin(a) * rad));
    c.text(QRectF(c.r.left(), c.r.bottom() - 18 * c.z, c.r.width(), 18 * c.z), display_text(c));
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

void draw_lines(Ctx &c, const std::vector<std::vector<std::pair<double, double>>> &series,
                std::optional<double> lo, std::optional<double> hi)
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
    if (x1 <= x0) {
        x1 = x0 + 1;
    }
    if (y1 <= y0)
        y1 = y0 + 1;
    const QRectF plot = c.r.adjusted(6 * c.z, 6 * c.z, -6 * c.z, -6 * c.z);
    // axes and a light grid
    c.p.setPen(QPen(qc(c.look.grid_major), 1));
    for (int i = 1; i < 4; ++i) {
        const double y = plot.top() + plot.height() * i / 4;
        c.p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
    }
    c.p.setPen(QPen(qc(c.look.frame), 1));
    c.p.drawLine(plot.bottomLeft(), plot.bottomRight());
    c.p.drawLine(plot.bottomLeft(), plot.topLeft());
    std::size_t k = 0;
    for (const auto &s : series) {
        if (s.empty()) {
            ++k;
            continue;
        }
        QPainterPath path;
        bool first = true;
        for (const auto &[x, y] : s) {
            const QPointF pt(plot.left() + (x - x0) / (x1 - x0) * plot.width(),
                             plot.bottom() -
                                 (std::clamp(y, y0, y1) - y0) / (y1 - y0) * plot.height());
            first ? path.moveTo(pt) : path.lineTo(pt);
            first = false;
        }
        c.p.setBrush(Qt::NoBrush);
        c.p.setPen(QPen(series_colors[k % 6], 1.5));
        c.p.drawPath(path);
        ++k;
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
    draw_lines(c, series, lo, hi);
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
    const double mx = std::max(*std::max_element(counts.begin(), counts.end()), 1.0);
    const QRectF plot = c.r.adjusted(6 * c.z, 6 * c.z, -6 * c.z, -6 * c.z);
    const double w = plot.width() / static_cast<double>(counts.size());
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(series_colors[0]);
    for (std::size_t i = 0; i < counts.size(); ++i) {
        const double h = counts[i] / mx * plot.height();
        c.p.drawRect(
            QRectF(plot.left() + w * static_cast<double>(i) + 1, plot.bottom() - h, w - 2, h));
    }
}

void draw_lines_of_text(Ctx &c, const std::vector<QString> &lines, bool from_bottom)
{
    frame(c);
    const double lh = 14 * c.z;
    const int fit = std::max(1, static_cast<int>((c.r.height() - 4) / lh));
    const int n = static_cast<int>(lines.size());
    const int first = std::max(0, n - fit);
    for (int i = first; i < n; ++i) {
        const double y = c.r.top() + 2 + (i - first) * lh;
        c.text(QRectF(c.r.left() + 4, y, c.r.width() - 8, lh), lines[static_cast<std::size_t>(i)],
               Qt::AlignVCenter | Qt::AlignLeft, 10.5);
    }
    (void)from_bottom;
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
        c.p.setPen(QPen(series_colors[ch % 6], 1));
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

void draw_widget(QPainter &p, const NodeView &n, const QRectF &rect, const Value *state,
                 const Look &look, double zoom, bool selected)
{
    Ctx c{p, n, rect, state, look, zoom};
    p.save();
    const std::string &k = n.widget.value_or("");
    if (k == "button")
        draw_button(c);
    else if (k == "toggle")
        draw_toggle(c);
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
    else {
        frame(c); // video and unknown kinds: a frame with the name
        c.text(c.r, QString::fromStdString(k));
    }
    if (selected) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(qc(look.accent), 2));
        p.drawRect(rect.adjusted(-2, -2, 2, 2));
    }
    if (const auto it = n.attrs.find("label"); it != n.attrs.end()) {
        p.setFont(c.font(10));
        p.setPen(qc(look.weak));
        p.drawText(QPointF(rect.left(), rect.top() - 3 * zoom),
                   QString::fromStdString(to_string(it->second)));
    }
    p.restore();
}

} // namespace hy::editor_widgets
