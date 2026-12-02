#include "hy/editor_widgets/note_bar.hpp"

#include <QMouseEvent>
#include <QPainter>

#include "hy/editor_core/widgets_model.hpp"
#include "hy/editor_widgets/drawing.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

using editor::Rgba;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

const char *const tones[] = {"text", "weak", "dim"};

} // namespace

NoteBar::NoteBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("notebar"));
    setFixedSize(bar_size());
    hide();
}

void NoteBar::set_look(const editor::Look &look)
{
    look_ = look;
    update();
}

void NoteBar::set_state(int size, const QString &tone)
{
    if (size_ == size && tone_ == tone)
        return;
    size_ = size;
    tone_ = tone;
    update();
}

QRect NoteBar::size_rect(int step) const
{
    return {2 + step * 30, 2, 30, 24};
}

QRect NoteBar::tone_rect(int index) const
{
    return {128 + index * 24, 2, 24, 24};
}

QRect NoteBar::bin_rect() const
{
    return {206, 2, 28, 24};
}

void NoteBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    draw_tray(p, rect(), look_);
    // S M L XL; the current one has the hover fill and the text colour
    static const char *const labels[] = {"S", "M", "L", "XL"};
    QFont f = font();
    f.setPixelSize(11);
    p.setFont(f);
    for (int i = 0; i < 4; ++i) {
        if (i == size_)
            p.fillRect(size_rect(i), qc(look_.hover));
        p.setPen(qc(i == size_ ? look_.text : look_.weak));
        p.drawText(size_rect(i), Qt::AlignCenter, QString::fromLatin1(labels[i]));
    }
    p.setPen(QPen(qc(look_.border), static_cast<qreal>(editor::line_thin)));
    p.drawLine(125, 5, 125, 22);
    p.drawLine(203, 5, 203, 22);
    // the tone: three dots, the colour of what the text will be; the current one is on a fill
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 3; ++i) {
        if (tone_ == QLatin1String(tones[i]))
            p.fillRect(tone_rect(i), qc(look_.hover));
        p.setBrush(note_tone_color(tones[i], look_));
        p.drawEllipse(QRectF(tone_rect(i)).center(), 5.0, 5.0);
    }
    // the bin: a lid and a body with two slits
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(qc(look_.weak), static_cast<qreal>(editor::line_normal), Qt::SolidLine,
                  Qt::RoundCap, Qt::RoundJoin));
    const QPointF c = QRectF(bin_rect()).center();
    p.drawLine(QPointF(c.x() - 5, c.y() - 4), QPointF(c.x() + 5, c.y() - 4));
    p.drawLine(QPointF(c.x() - 2, c.y() - 6), QPointF(c.x() + 2, c.y() - 6));
    p.drawPolyline(QPolygonF({{c.x() - 4, c.y() - 3},
                              {c.x() - 3.2, c.y() + 6},
                              {c.x() + 3.2, c.y() + 6},
                              {c.x() + 4, c.y() - 3}}));
    p.drawLine(QPointF(c.x() - 1, c.y() - 1), QPointF(c.x() - 1, c.y() + 4));
    p.drawLine(QPointF(c.x() + 1, c.y() - 1), QPointF(c.x() + 1, c.y() + 4));
}

void NoteBar::mousePressEvent(QMouseEvent *e)
{
    e->accept();
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint at = e->position().toPoint();
    for (int i = 0; i < 4; ++i)
        if (size_rect(i).contains(at))
            return Q_EMIT size_chosen(i);
    for (int i = 0; i < 3; ++i)
        if (tone_rect(i).contains(at))
            return Q_EMIT tone_chosen(QString::fromLatin1(tones[i]));
    if (bin_rect().contains(at))
        Q_EMIT delete_requested();
}

} // namespace hy::editor_widgets
