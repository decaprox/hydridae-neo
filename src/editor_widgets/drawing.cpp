#include "hy/editor_widgets/drawing.hpp"

#include <cmath>

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QRegion>

namespace hy::editor_widgets {

using editor::DimensionLine;
using editor::Look;
using editor::Rgba;
using editor::Vec2;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

QPointF qp(Vec2 v)
{
    return {static_cast<qreal>(v.x), static_cast<qreal>(v.y)};
}

} // namespace

QFont dimension_font()
{
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(11);
    return f;
}

void draw_dimension(QPainter &p, const DimensionLine &d, const QColor &ink, const QColor &halo,
                    const QString &text)
{
    p.save();
    // a thin line is crisp on the middle of a pixel
    const auto snap = [&](Vec2 v) {
        QPointF q = qp(v);
        if (d.vertical)
            q.setX(std::floor(q.x()) + 0.5);
        else
            q.setY(std::floor(q.y()) + 0.5);
        return q;
    };
    const QPointF shift = snap(d.a) - qp(d.a);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(ink, static_cast<qreal>(editor::line_thin)));
    p.drawLine(snap(d.a), snap(d.b));
    for (const auto &t : d.tick)
        p.drawLine(qp(t[0]) + shift, qp(t[1]) + shift);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (d.arrows) {
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        for (const auto &a : d.arrow)
            p.drawPolygon(QPolygonF{qp(a[0]) + shift, qp(a[1]) + shift, qp(a[2]) + shift});
    }
    if (!text.isEmpty()) {
        const QFont f = dimension_font();
        const double w = QFontMetricsF(f).horizontalAdvance(text);
        QPainterPath digits;
        digits.addText(QPointF(-w / 2, 0), f, text);
        p.translate(qp(d.label));
        if (d.vertical)
            p.rotate(-90);
        p.strokePath(digits, QPen(halo, 6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.fillPath(digits, ink);
    }
    p.restore();
}

void draw_object_dimensions(QPainter &p, const Look &look, const QRectF &screen, const QRectF &view,
                            const QSizeF &units, float below, float beside)
{
    const auto rect = [](const QRectF &r) {
        return editor::Rect{static_cast<float>(r.x()), static_cast<float>(r.y()),
                            static_cast<float>(r.width()), static_cast<float>(r.height())};
    };
    const auto d = editor::object_dimensions(rect(screen), rect(view), below, beside);
    const auto number = [](double v) { return QString::number(std::lround(v)); };
    draw_dimension(p, d.width, qc(look.selection), qc(look.bg), number(units.width()));
    draw_dimension(p, d.height, qc(look.selection), qc(look.bg), number(units.height()));
}

void draw_tray(QPainter &p, const QRectF &r, const Look &look, bool lit)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(r, qc(lit ? look.hover : look.panel));
    const auto heavy = static_cast<qreal>(editor::line_heavy);
    const auto thin = static_cast<qreal>(editor::line_thin);
    p.fillRect(QRectF(r.left(), r.top(), r.width(), heavy), qc(look.rule));
    p.fillRect(QRectF(r.left(), r.bottom() - thin, r.width(), thin), qc(look.rule));
    p.restore();
}

void draw_table_rules(QPainter &p, const QRectF &r, const Look &look)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto heavy = static_cast<qreal>(editor::line_heavy);
    p.fillRect(QRectF(r.left(), r.top(), r.width(), heavy), qc(look.rule));
    p.fillRect(QRectF(r.left(), r.bottom() - heavy, r.width(), heavy), qc(look.rule));
    p.restore();
}

void draw_hatching(QPainter &p, const QRectF &outer, const QRectF &sheet, const Look &look)
{
    p.save();
    p.setClipRegion(QRegion(outer.toAlignedRect()) - QRegion(sheet.toRect()));
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(qc(look.hover), static_cast<qreal>(editor::line_thin)));
    for (double x = outer.left() - outer.height(); x < outer.right(); x += hatch_step)
        p.drawLine(QPointF(x, outer.bottom()), QPointF(x + outer.height(), outer.top()));
    p.restore();
}

QPainterPath wire_path(const std::vector<Vec2> &route, const std::vector<editor::Hop> &hops,
                       float radius)
{
    if (route.empty())
        return {};
    QPainterPath path(qp(route[0]));
    const auto r = static_cast<qreal>(radius);
    auto hop = hops.begin();
    for (std::size_t i = 1; i < route.size(); ++i) {
        const bool rightwards = route[i].x > route[i - 1].x;
        for (; hop != hops.end() && hop->segment == i - 1; ++hop) {
            const QPointF c = qp(hop->at);
            path.lineTo(c.x() + (rightwards ? -r : r), c.y());
            // over the top: Qt counts angles counter-clockwise, 90 degrees is up
            path.arcTo(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), rightwards ? 180 : 0,
                       rightwards ? -180 : 180);
        }
        path.lineTo(qp(route[i]));
    }
    return path;
}

namespace {

QFont math_font(double px, bool italic)
{
    // the TeX face first; the others fill in what it lacks (Greek, ∞, ≤) or replace it
    static const QStringList families{QStringLiteral("Latin Modern Roman"),
                                      QStringLiteral("Latin Modern Math"),
                                      QStringLiteral("STIX Two Text"), QStringLiteral("CMU Serif"),
                                      QStringLiteral("DejaVu Serif")};
    QFont f;
    f.setFamilies(families);
    f.setStyleHint(QFont::Serif);
    f.setPixelSize(std::max(1, static_cast<int>(std::lround(px))));
    f.setItalic(italic);
    return f;
}

void draw_delim(QPainter &p, const editor::MathDelim &d, QPointF o, double em)
{
    using K = editor::MathDelim::Kind;
    const auto X = [&](double f) { return o.x() + (static_cast<double>(d.x) + f * d.w) * em; };
    const double top = o.y() + static_cast<double>(d.top) * em;
    const double bottom = o.y() + static_cast<double>(d.bottom) * em;
    const double mid = (top + bottom) / 2;
    QPainterPath path;
    switch (d.kind) {
    case K::LParen:
    case K::RParen: {
        const double out = d.kind == K::LParen ? 0.78 : 0.22, in = 1 - out;
        path.moveTo(X(out), top);
        path.cubicTo(X(in), top + (bottom - top) * 0.2, X(in), bottom - (bottom - top) * 0.2,
                     X(out), bottom);
        break;
    }
    case K::Bar:
        path.moveTo(X(0.5), top);
        path.lineTo(X(0.5), bottom);
        break;
    case K::LFloor:
    case K::LCeil:
        path.moveTo(X(0.75), d.kind == K::LCeil ? top : bottom);
        path.lineTo(X(0.35), d.kind == K::LCeil ? top : bottom);
        path.moveTo(X(0.35), top);
        path.lineTo(X(0.35), bottom);
        break;
    case K::RFloor:
    case K::RCeil:
        path.moveTo(X(0.25), d.kind == K::RCeil ? top : bottom);
        path.lineTo(X(0.65), d.kind == K::RCeil ? top : bottom);
        path.moveTo(X(0.65), top);
        path.lineTo(X(0.65), bottom);
        break;
    case K::LBrace: {
        const double q = std::min(0.22 * em, (bottom - top) / 5);
        path.moveTo(X(0.9), top);
        path.quadTo(X(0.5), top, X(0.5), top + q);
        path.lineTo(X(0.5), mid - q);
        path.quadTo(X(0.5), mid, X(0.1), mid);
        path.quadTo(X(0.5), mid, X(0.5), mid + q);
        path.lineTo(X(0.5), bottom - q);
        path.quadTo(X(0.5), bottom, X(0.9), bottom);
        break;
    }
    }
    p.drawPath(path);
}

} // namespace

void draw_math(QPainter &p, const editor::MathLayout &m, QPointF origin, double em,
               const QColor &ink)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setBrush(Qt::NoBrush);
    for (const editor::MathRun &r : m.runs) {
        const QFont f =
            math_font(static_cast<double>(r.size) * em, r.style == editor::MathRun::Style::Italic);
        p.setFont(f);
        p.setPen(ink);
        const QString text = QString::fromStdString(r.text);
        const double cell = static_cast<double>(r.w) * em;
        const double adv = QFontMetricsF(f).horizontalAdvance(text);
        const QPointF base(origin.x() + static_cast<double>(r.x) * em,
                           origin.y() + static_cast<double>(r.y) * em);
        if (adv > cell && adv > 0) { // wider than estimated: narrowed into its cell
            p.save();
            p.translate(base);
            p.scale(cell / adv, 1.0);
            p.drawText(QPointF(0, 0), text);
            p.restore();
        } else {
            p.drawText(base + QPointF((cell - adv) / 2, 0), text);
        }
    }
    for (const editor::MathRule &r : m.rules) {
        p.setPen(QPen(ink, std::max(0.8, static_cast<double>(r.width) * em), Qt::SolidLine,
                      Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(origin.x() + static_cast<double>(r.x1) * em,
                           origin.y() + static_cast<double>(r.y1) * em),
                   QPointF(origin.x() + static_cast<double>(r.x2) * em,
                           origin.y() + static_cast<double>(r.y2) * em));
    }
    p.setPen(QPen(ink, std::max(0.8, 0.06 * em), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const editor::MathDelim &d : m.delims)
        draw_delim(p, d, origin, em);
    p.restore();
}

void draw_python_sign(QPainter &p, const QRectF &square, const QColor &ink, const QColor &paper)
{
    // two blocks, one up-left (filled) and one down-right (outlined), overlapping in the middle,
    // each with an eye: the two snakes of Python, small enough for a box
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const double u = square.width() / 12.0;
    const QPointF o = square.topLeft();
    const auto at = [&](double x, double y) { return o + QPointF(x * u, y * u); };
    const double r = 2.0 * u;
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawRoundedRect(QRectF(at(0.5, 0.5), at(7.5, 7.5)), r, r);
    p.setBrush(paper);
    p.setPen(QPen(ink, std::max(1.0, 1.4 * u)));
    p.drawRoundedRect(QRectF(at(4.5, 4.5), at(11.5, 11.5)), r, r);
    p.setPen(Qt::NoPen);
    p.setBrush(paper);
    p.drawEllipse(at(2.6, 2.6), 0.9 * u, 0.9 * u);
    p.setBrush(ink);
    p.drawEllipse(at(9.4, 9.4), 0.9 * u, 0.9 * u);
    p.restore();
}

} // namespace hy::editor_widgets
