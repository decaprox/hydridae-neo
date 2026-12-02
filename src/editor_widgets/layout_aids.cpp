#include "hy/editor_widgets/layout_aids.hpp"

#include <algorithm>
#include <cmath>

#include <QFontDatabase>

namespace hy::editor_widgets {

using editor::Rgba;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

QFont label_font()
{
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(11);
    return f;
}

} // namespace

void draw_guides(QPainter &p, const AidsMap &m, const editor::Look &look,
                 const std::vector<editor::Guide> &guides)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(qc(look.guide), 1, Qt::DashLine));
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
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setFont(label_font());
    const QFontMetrics fm(label_font());
    for (const editor::Gap &g : gaps) {
        const QPointF a = g.horizontal
                              ? m.at(static_cast<double>(g.from), static_cast<double>(g.across))
                              : m.at(static_cast<double>(g.across), static_cast<double>(g.from));
        const QPointF b = g.horizontal
                              ? m.at(static_cast<double>(g.to), static_cast<double>(g.across))
                              : m.at(static_cast<double>(g.across), static_cast<double>(g.to));
        p.setPen(QPen(qc(look.guide), 1));
        p.drawLine(a, b);
        const double t = 3.5; // a tick at each end
        if (g.horizontal) {
            p.drawLine(QPointF(a.x(), a.y() - t), QPointF(a.x(), a.y() + t));
            p.drawLine(QPointF(b.x(), b.y() - t), QPointF(b.x(), b.y() + t));
        } else {
            p.drawLine(QPointF(a.x() - t, a.y()), QPointF(a.x() + t, a.y()));
            p.drawLine(QPointF(b.x() - t, b.y()), QPointF(b.x() + t, b.y()));
        }
        // the value, on a plate of the canvas colour so that it reads over the grid
        const QString text = QString::number(static_cast<int>(std::lround(g.value)));
        const QPointF c((a.x() + b.x()) / 2, (a.y() + b.y()) / 2);
        const QRectF plate(c.x() - fm.horizontalAdvance(text) / 2.0 - 3, c.y() - 7,
                           fm.horizontalAdvance(text) + 6, 14);
        p.fillRect(plate, qc(look.bg));
        p.setPen(qc(look.guide));
        p.drawText(plate, Qt::AlignCenter, text);
    }
    p.restore();
}

void draw_group_frame(QPainter &p, const editor::Look &look, const QRectF &screen)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(qc(look.selection), 1, Qt::DashLine));
    p.drawRect(screen.adjusted(-3, -3, 3, 3));
    p.restore();
}

void draw_size_chip(QPainter &p, const editor::Look &look, const QRectF &screen,
                    const QString &text, const QRectF &view)
{
    p.save();
    QFont f = label_font();
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);
    const QSizeF size(fm.horizontalAdvance(text) + 16, 18);
    double x = screen.right() + 8, y = screen.top();
    x = std::min(x, view.right() - size.width() - 2);
    y = std::clamp(y, view.top() + 2, view.bottom() - size.height() - 2);
    const QRectF plate(QPointF(x, y), size);
    p.setPen(Qt::NoPen);
    p.setBrush(qc(look.selection));
    p.drawRect(plate);
    p.setPen(qc(look.bg));
    p.drawText(plate, Qt::AlignCenter, text);
    p.restore();
}

} // namespace hy::editor_widgets
