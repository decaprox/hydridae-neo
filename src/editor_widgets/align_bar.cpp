#include "hy/editor_widgets/align_bar.hpp"

#include <QMouseEvent>
#include <QPainter>

#include "hy/editor_widgets/drawing.hpp"

namespace hy::editor_widgets {

using editor::Rgba;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

/// One icon of the bar in a box of 16 x 16 around `c`: a line and two bars on it.
void draw_icon(QPainter &p, int index, const QPointF &c, const QColor &ink)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(ink, static_cast<qreal>(editor::line_normal)));
    p.setBrush(Qt::NoBrush);
    const auto line = [&](double x0, double y0, double x1, double y1) {
        p.drawLine(QPointF(c.x() + x0, c.y() + y0), QPointF(c.x() + x1, c.y() + y1));
    };
    const auto box = [&](double x, double y, double w, double h) {
        p.drawRect(QRectF(c.x() + x, c.y() + y, w, h));
    };
    switch (index) {
    case 0: // left
        line(-6, -6, -6, 6), box(-5, -5, 10, 3), box(-5, 1, 6, 3);
        break;
    case 1: // centre
        line(0, -6, 0, 6), box(-5, -5, 10, 3), box(-3, 1, 6, 3);
        break;
    case 2: // right
        line(6, -6, 6, 6), box(-5, -5, 10, 3), box(0, 1, 5, 3);
        break;
    case 3: // top
        line(-6, -6, 6, -6), box(-5, -5, 3, 10), box(1, -5, 3, 6);
        break;
    case 4: // middle
        line(-6, 0, 6, 0), box(-5, -5, 3, 10), box(1, -3, 3, 6);
        break;
    case 5: // bottom
        line(-6, 6, 6, 6), box(-5, -5, 3, 10), box(1, 0, 3, 5);
        break;
    case 6: // distribute horizontally: two walls and a bar between
        line(-6, -6, -6, 6), line(6, -6, 6, 6), box(-2, -4, 4, 8);
        break;
    case 7: // vertically
        line(-6, -6, 6, -6), line(-6, 6, 6, 6), box(-4, -2, 8, 4);
        break;
    default:
        break;
    }
    p.restore();
}

} // namespace

AlignBar::AlignBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("alignbar"));
    setFixedSize(bar_size());
    setMouseTracking(true);
    hide();
}

void AlignBar::set_look(const editor::Look &look)
{
    look_ = look;
    update();
}

void AlignBar::set_distribute_enabled(bool enabled)
{
    if (distribute_enabled_ == enabled)
        return;
    distribute_enabled_ = enabled;
    update();
}

QRect AlignBar::button_rect(int index) const
{
    // three and a line, three and a line, two: buttons of 22 x 24, the lines 4 px apart
    const int x = index < 3   ? 4 + index * 22
                  : index < 6 ? 76 + (index - 3) * 22
                              : 148 + (index - 6) * 22;
    return {x, 2, 22, 24};
}

int AlignBar::button_at(const QPoint &p) const
{
    for (int i = 0; i < button_count; ++i)
        if (button_rect(i).contains(p))
            return i;
    return -1;
}

void AlignBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    draw_tray(p, rect(), look_);
    p.setPen(QPen(qc(look_.border), static_cast<qreal>(editor::line_thin)));
    p.drawLine(72, 5, 72, 22);
    p.drawLine(144, 5, 144, 22);
    for (int i = 0; i < button_count; ++i) {
        const QRect r = button_rect(i);
        if (hover_ == i && enabled_at(i))
            p.fillRect(r, qc(look_.hover));
        draw_icon(p, i, QRectF(r).center() + QPointF(0.5, 0.5),
                  qc(!enabled_at(i) ? look_.scroll
                     : hover_ == i  ? look_.text
                                    : look_.weak));
    }
}

void AlignBar::mousePressEvent(QMouseEvent *e)
{
    e->accept();
    if (e->button() != Qt::LeftButton)
        return;
    const int i = button_at(e->position().toPoint());
    if (i < 0 || !enabled_at(i))
        return;
    using editor::Align;
    using editor::Distribute;
    static const Align aligns[] = {Align::Left, Align::HCenter, Align::Right,
                                   Align::Top,  Align::VMiddle, Align::Bottom};
    if (i < 6)
        Q_EMIT align_requested(aligns[i]);
    else
        Q_EMIT distribute_requested(i == 6 ? Distribute::Horizontal : Distribute::Vertical);
}

void AlignBar::mouseMoveEvent(QMouseEvent *e)
{
    const int i = button_at(e->position().toPoint());
    if (i != hover_) {
        hover_ = i;
        update();
    }
}

void AlignBar::leaveEvent(QEvent *)
{
    hover_ = -1;
    update();
}

} // namespace hy::editor_widgets
