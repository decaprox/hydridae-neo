#include "hy/editor_widgets/layout_aids.hpp"

#include <cmath>

#include "hy/editor_widgets/drawing.hpp"

namespace hy::editor_widgets {

using editor::Rgba;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

} // namespace

void draw_guides(QPainter &p, const AidsMap &m, const editor::Look &look,
                 const std::vector<editor::Guide> &guides)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(qc(look.guide), static_cast<qreal>(editor::line_thin)));
    constexpr double extra = 12; // the line runs past the objects it joins
    for (const editor::Guide &g : guides) {
        if (g.vertical) {
            const double x = std::round(m.ox + static_cast<double>(g.at) * m.zoom) + 0.5;
            p.drawLine(QPointF(x, m.oy + static_cast<double>(g.from) * m.zoom - extra),
                       QPointF(x, m.oy + static_cast<double>(g.to) * m.zoom + extra));
        } else {
            const double y = std::round(m.oy + static_cast<double>(g.at) * m.zoom) + 0.5;
            p.drawLine(QPointF(m.ox + static_cast<double>(g.from) * m.zoom - extra, y),
                       QPointF(m.ox + static_cast<double>(g.to) * m.zoom + extra, y));
        }
    }
    p.restore();
}

void draw_gaps(QPainter &p, const AidsMap &m, const editor::Look &look,
               const std::vector<editor::Gap> &gaps)
{
    for (const editor::Gap &g : gaps) {
        const QPointF a = g.horizontal
                              ? m.at(static_cast<double>(g.from), static_cast<double>(g.across))
                              : m.at(static_cast<double>(g.across), static_cast<double>(g.from));
        const QPointF b = g.horizontal
                              ? m.at(static_cast<double>(g.to), static_cast<double>(g.across))
                              : m.at(static_cast<double>(g.across), static_cast<double>(g.to));
        const auto v = [](QPointF q) {
            return editor::Vec2{static_cast<float>(q.x()), static_cast<float>(q.y())};
        };
        draw_dimension(p, editor::dimension_line(v(a), v(b)), qc(look.guide), qc(look.bg),
                       QString::number(std::lround(g.value)));
    }
}

} // namespace hy::editor_widgets
