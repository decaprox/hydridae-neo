#include "hy/editor_widgets/floating_window.hpp"

#include <algorithm>

#include <QFontDatabase>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>

#include "hy/editor_widgets/drawing.hpp"

namespace hy::editor_widgets {

using editor::Look;
using editor::Rgba;
using editor::WindowLayout;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

} // namespace

FloatingWindow::FloatingWindow(QString id, QString title, QWidget *parent)
    : QWidget(parent)
    , id_(std::move(id))
    , title_(std::move(title))
{
    setObjectName(QStringLiteral("floatingwindow"));
    setMouseTracking(true);
    setAutoFillBackground(false);
    hide(); // the shell shows it once the patch is up
}

void FloatingWindow::set_look(const Look &look)
{
    look_ = look;
    update();
}

void FloatingWindow::set_scale(double scale)
{
    scale_ = scale;
    fit_to_parent();
    update();
}

void FloatingWindow::set_caption(const QString &caption)
{
    if (caption_ == caption)
        return;
    caption_ = caption;
    update();
}

void FloatingWindow::set_content(QWidget *content)
{
    content_ = content;
    content_->setParent(this);
    layout_content();
    content_->setVisible(!folded());
}

void FloatingWindow::set_min_size(const QSize &size)
{
    min_size_ = size;
}

// ------------------------------------------------------------------ state

void FloatingWindow::set_shown(bool shown)
{
    shown_ = shown;
    update_visibility();
}

void FloatingWindow::set_host_visible(bool on)
{
    host_ = on;
    update_visibility();
}

void FloatingWindow::set_available(bool on)
{
    if (available_ == on)
        return; // asked on every poll tick: only a change touches the widget
    available_ = on;
    update_visibility();
}

void FloatingWindow::update_visibility()
{
    setVisible(shown_ && host_ && available_);
}

void FloatingWindow::set_collapsed(bool collapsed)
{
    if (collapsed_ == collapsed)
        return;
    const bool was = folded();
    collapsed_ = collapsed;
    if (folded() != was)
        apply_fold();
}

void FloatingWindow::set_auto_folded(bool on)
{
    if (auto_folded_ == on)
        return;
    const bool was = folded();
    auto_folded_ = on;
    if (folded() != was)
        apply_fold();
}

void FloatingWindow::apply_fold()
{
    if (!folded())
        rect_ = clamped(placed_ ? want_ : rect_, false); // unfolded, it may no longer fit
    apply_geometry();
    layout_content();
    if (content_)
        content_->setVisible(!folded());
    update();
}

void FloatingWindow::set_pinned(bool pinned)
{
    pinned_ = pinned;
    update();
}

void FloatingWindow::resize_normal(const QSize &size)
{
    rect_.setSize(size);
    rect_ = clamped(rect_, folded());
    if (placed_)
        want_ = QRect(want_.topLeft(), rect_.size());
    apply_geometry();
}

void FloatingWindow::place(const QRect &rect)
{
    rect_ = clamped(rect, folded());
    want_ = rect_;
    placed_ = true;
    apply_geometry();
}

WindowLayout FloatingWindow::layout() const
{
    WindowLayout l;
    l.placed = placed_;
    const QRect r = placed_ ? want_ : rect_;
    l.x = r.x(), l.y = r.y(), l.w = r.width(), l.h = r.height();
    l.visible = shown_;
    l.collapsed = collapsed_;
    l.pinned = pinned_;
    return l;
}

void FloatingWindow::apply_layout(const WindowLayout &l)
{
    shown_ = l.visible;
    collapsed_ = l.collapsed;
    pinned_ = l.pinned;
    placed_ = l.placed && l.w > 0 && l.h > 0;
    if (placed_)
        rect_ = want_ = QRect(l.x, l.y, l.w, l.h);
    fit_to_parent();
    update_visibility();
    layout_content();
    if (content_)
        content_->setVisible(!folded());
    update();
}

void FloatingWindow::reset()
{
    placed_ = false;
    collapsed_ = false;
    pinned_ = false;
    shown_ = default_shown_;
    fit_to_parent();
    update_visibility();
    layout_content();
    if (content_)
        content_->setVisible(!folded());
    update();
}

void FloatingWindow::host_resized()
{
    sized_ = true;
    fit_to_parent();
}

void FloatingWindow::fit_to_parent()
{
    if (!parentWidget() || !sized_)
        return;
    if (!placed_)
        rect_ = default_rect_ ? default_rect_(parentWidget()->size(), scale_)
                              : QRect(px(8), px(42), px(200), px(300));
    else
        rect_ = want_; // the user's place, squeezed in only as far as this parent needs
    rect_ = clamped(rect_, folded());
    apply_geometry();
}

QRect FloatingWindow::clamped(QRect r, bool folded) const
{
    const QWidget *p = parentWidget();
    if (!sized_ || !p || p->width() <= 0 || p->height() <= 0)
        return r;
    const int h_folded = title_height() + 2;
    int w = std::min(std::max(r.width(), min_size_.width()), p->width());
    int h = std::min(std::max(r.height(), min_size_.height()), p->height());
    const int h_eff = folded ? h_folded : h;
    const int x = std::clamp(r.x(), 0, std::max(0, p->width() - w));
    const int y = std::clamp(r.y(), 0, std::max(0, p->height() - h_eff));
    return QRect(x, y, w, h);
}

void FloatingWindow::apply_geometry()
{
    setGeometry(folded() ? QRect(rect_.topLeft(), QSize(rect_.width(), title_height() + 2))
                         : rect_);
}

void FloatingWindow::layout_content()
{
    if (!content_ || folded())
        return;
    // between the hairline under the title and the rule at the bottom; there are no sides
    content_->setGeometry(0, title_height() + 1, width(),
                          std::max(0, height() - title_height() - 3));
}

void FloatingWindow::resizeEvent(QResizeEvent *)
{
    layout_content();
}

// ------------------------------------------------------------------ parts

int FloatingWindow::title_height() const
{
    return px(24);
}

QRect FloatingWindow::part_rect(Part part) const
{
    const int s = px(20), top = (title_height() - s) / 2;
    const QRect close(width() - px(4) - s, top, s, s);
    switch (part) {
    case Part::Close:
        return close;
    case Part::Collapse:
        return {}; // no button: a double click on the title folds the window
    case Part::Pin:
        return close.translated(-px(22), 0);
    case Part::Title:
        return QRect(0, 0, close.x() - px(22), title_height());
    case Part::Resize:
        return QRect(width() - px(14), height() - px(14), px(14), px(14));
    case Part::None:
        break;
    }
    return {};
}

FloatingWindow::Part FloatingWindow::part_at(const QPoint &p) const
{
    for (const Part part : {Part::Pin, Part::Close})
        if (part_rect(part).contains(p))
            return part;
    if (!folded() && part_rect(Part::Resize).contains(p))
        return Part::Resize;
    if (p.y() < title_height())
        return Part::Title;
    return Part::None;
}

void FloatingWindow::set_hover(Part part)
{
    if (hover_ == part)
        return;
    hover_ = part;
    setCursor(part == Part::Resize ? Qt::SizeFDiagCursor : Qt::ArrowCursor);
    update();
}

// ------------------------------------------------------------------ painting

void FloatingWindow::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const int th = title_height();
    // a window is a table: a heavy rule on top and at the bottom, a hairline under the title, no
    // sides and no shadow (editor-style §4.12.2)
    p.fillRect(rect(), qc(look_.panel));
    draw_table_rules(p, rect(), look_);
    if (!folded()) {
        p.setPen(QPen(qc(look_.border), static_cast<qreal>(editor::line_thin)));
        p.drawLine(0, th, width(), th);
    }
    // the grip: two columns of three dots
    p.setPen(Qt::NoPen);
    p.setBrush(qc(look_.dim));
    const int dot = std::max(1, px(2));
    for (int c = 0; c < 2; ++c)
        for (int r = 0; r < 3; ++r)
            p.drawRect(px(7) + c * px(4), th / 2 - px(6) + r * px(5), dot, dot);
    // the title and the caption
    QFont f = font();
    f.setBold(true);
    f.setPixelSize(std::max(6, px(12)));
    p.setFont(f);
    p.setPen(qc(look_.text));
    const int tx = px(22);
    const QFontMetrics fm(f);
    const int title_w = fm.horizontalAdvance(title_);
    p.drawText(QRect(tx, 0, title_w + 2, th), Qt::AlignVCenter | Qt::AlignLeft, title_);
    if (!caption_.isEmpty()) {
        QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        mono.setPixelSize(std::max(6, px(11)));
        p.setFont(mono);
        p.setPen(qc(look_.dim));
        const int cx = tx + title_w + px(8);
        const int room = part_rect(Part::Pin).x() - px(6) - cx;
        if (room > px(20))
            p.drawText(QRect(cx, 0, room, th), Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetrics(mono).elidedText(caption_, Qt::ElideRight, room));
    }
    // the buttons: pin, close (a double click on the title folds the window)
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const Part part : {Part::Pin, Part::Close}) {
        const QRect r = part_rect(part);
        if (hover_ == part)
            p.fillRect(r, qc(look_.hover));
        const QPointF c = QRectF(r).center();
        const double u = scale_;
        const QColor ink = qc(part == Part::Pin && pinned_ ? look_.selection : look_.weak);
        p.setPen(QPen(ink, static_cast<qreal>(editor::line_normal) * std::max(1.0, u),
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        switch (part) {
        case Part::Pin: { // a push pin, tilted: a cap, a body and a needle; filled when pinned
            p.save();
            p.translate(c);
            p.rotate(45);
            p.setBrush(pinned_ ? QBrush(ink) : QBrush(Qt::NoBrush));
            p.drawRect(QRectF(-3 * u, -6 * u, 6 * u, 2 * u));
            p.drawRect(QRectF(-2 * u, -4 * u, 4 * u, 5 * u));
            p.drawLine(QPointF(0, 1 * u), QPointF(0, 6 * u));
            p.restore();
            break;
        }
        case Part::Close:
            p.drawLine(QPointF(c.x() - 4 * u, c.y() - 4 * u),
                       QPointF(c.x() + 4 * u, c.y() + 4 * u));
            p.drawLine(QPointF(c.x() + 4 * u, c.y() - 4 * u),
                       QPointF(c.x() - 4 * u, c.y() + 4 * u));
            break;
        default:
            break;
        }
    }
    // the corner to resize by: two short diagonals
    if (!folded()) {
        p.setPen(QPen(qc(look_.dim), static_cast<qreal>(editor::line_thin)));
        const int r = width() - 3, b = height() - 4;
        p.drawLine(r - px(8), b, r, b - px(8));
        p.drawLine(r - px(4), b, r, b - px(4));
    }
}

// ------------------------------------------------------------------ the mouse

void FloatingWindow::mouseDoubleClickEvent(QMouseEvent *e)
{
    e->accept();
    // folded by the program, there is nothing to unfold: the user's fold is not toggled unseen
    if (e->button() == Qt::LeftButton && !auto_folded_ &&
        part_at(e->position().toPoint()) == Part::Title) {
        drag_ = Drag::None;
        set_collapsed(!collapsed_);
        Q_EMIT changed();
    }
}

void FloatingWindow::mousePressEvent(QMouseEvent *e)
{
    Q_EMIT raise_requested();
    e->accept();
    if (e->button() != Qt::LeftButton)
        return;
    switch (part_at(e->position().toPoint())) {
    case Part::Pin:
        set_pinned(!pinned_);
        Q_EMIT raise_requested(); // the pinned windows go over the others
        Q_EMIT changed();
        break;
    case Part::Collapse:
        set_collapsed(!collapsed_);
        Q_EMIT changed();
        break;
    case Part::Close:
        set_shown(false);
        Q_EMIT changed();
        break;
    case Part::Resize:
        drag_ = Drag::Resize;
        drag_from_ = e->globalPosition().toPoint();
        drag_rect_ = rect_;
        break;
    case Part::Title:
        drag_ = Drag::Move;
        drag_from_ = e->globalPosition().toPoint();
        drag_rect_ = rect_;
        break;
    case Part::None:
        break;
    }
}

void FloatingWindow::mouseMoveEvent(QMouseEvent *e)
{
    if (drag_ == Drag::None) {
        set_hover(part_at(e->position().toPoint()));
        return;
    }
    const QPoint d = e->globalPosition().toPoint() - drag_from_;
    QRect r = drag_rect_;
    if (drag_ == Drag::Move) {
        r.moveTo(drag_rect_.topLeft() + d);
    } else {
        r.setSize(QSize(drag_rect_.width() + d.x(), drag_rect_.height() + d.y()));
    }
    rect_ = clamped(r, folded());
    apply_geometry();
}

void FloatingWindow::mouseReleaseEvent(QMouseEvent *e)
{
    e->accept();
    if (drag_ == Drag::None)
        return;
    drag_ = Drag::None;
    placed_ = true;
    want_ = rect_;
    Q_EMIT changed();
}

void FloatingWindow::leaveEvent(QEvent *)
{
    set_hover(Part::None);
}

} // namespace hy::editor_widgets
