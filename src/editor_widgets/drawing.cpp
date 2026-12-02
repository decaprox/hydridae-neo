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

} // namespace hy::editor_widgets
