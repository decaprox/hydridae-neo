#include "hy/editor_widgets/panel_window.hpp"

#include <cmath>

#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

namespace {
Vec2 v2(QPointF p)
{
    return {static_cast<float>(p.x()), static_cast<float>(p.y())};
}
QRectF qr(const Rect &r)
{
    return {static_cast<qreal>(r.x), static_cast<qreal>(r.y), static_cast<qreal>(r.w),
            static_cast<qreal>(r.h)};
}
} // namespace

// ------------------------------------------------------------------ PanelView

PanelView::PanelView(Editor &editor, PanelCanvas &canvas, QWidget *parent)
    : QWidget(parent)
    , ed_(&editor)
    , pc_(&canvas)
{
    setMinimumSize(240, 160);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void PanelView::set_look(const Look &look)
{
    look_ = look;
    update();
}

void PanelView::set_present(bool on)
{
    present_ = on;
    pc_->present = on;
    if (on) {
        pc_->arrange = false;
        pc_->selected.reset();
    }
    fit();
    update();
}

void PanelView::fit()
{
    pc_->fit({static_cast<float>(width()), static_cast<float>(height())},
             present_ ? 0.0f : ruler_margin);
}

void PanelView::resizeEvent(QResizeEvent *)
{
    fit();
    update();
}

void PanelView::refresh()
{
    if (pc_->number_edit && !number_)
        open_number_editor();
    update();
}

namespace {
QColor qcol(Rgba c, int alpha = -1)
{
    return QColor(c.r, c.g, c.b, alpha < 0 ? c.a : alpha);
}
} // namespace

void PanelView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    fit();
    const double z = static_cast<double>(pc_->zoom);
    const Vec2 sheet = pc_->sheet_size();
    const Vec2 s0 = pc_->to_screen({0, 0}), s1 = pc_->to_screen(sheet);
    const QRectF sheet_r(static_cast<qreal>(s0.x), static_cast<qreal>(s0.y),
                         static_cast<qreal>(s1.x - s0.x), static_cast<qreal>(s1.y - s0.y));
    if (present_) { // the sheet and nothing else: the colour of the canvas all over
        p.fillRect(rect(), qcol(look_.bg));
    } else { // the desk is the colour of the windows, the sheet the colour of the canvas
        p.fillRect(rect(), qcol(look_.panel));
        p.fillRect(sheet_r, qcol(look_.bg));
        p.setPen(QPen(qcol(look_.border), 1));
        p.drawRect(sheet_r.adjusted(0, 0, -1, -1));
        draw_rulers(p);
    }
    if (pc_->arrange) { // arranging: a grid of dots on the sheet, a step of 20 panel units
        const double step = static_cast<double>(panel_grid) * z;
        if (step >= 6) {
            p.setPen(Qt::NoPen);
            p.setBrush(qcol(look_.border));
            for (double y = sheet_r.top() + step; y < sheet_r.bottom() - 1; y += step)
                for (double x = sheet_r.left() + step; x < sheet_r.right() - 1; x += step)
                    p.drawRect(QRectF(x - 0.75, y - 0.75, 1.5, 1.5));
        }
    }
    p.save();
    p.setClipRect(present_ ? QRectF(rect()) : sheet_r.adjusted(-4, -4, 4, 4));
    flash_.reset_round();
    for (const NodeView *n : pc_->panel_nodes()) {
        Rect r = pc_->rect_of(*n);
        if (const auto live = pc_->live_rect(*n))
            r = *live;
        const bool sel = pc_->arrange && pc_->selected == n->id;
        const Value *st = ed_->session().widget_state(n->id);
        draw_widget(p, *n, qr(r), st, look_, z, sel,
                    n->widget && (*n->widget == "button" || *n->widget == "message")
                        ? flash_.level(n->id.v, st)
                        : 0.0);
        if (pc_->arrange && !sel) { // every widget shows its frame, so that it can be grabbed
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(qcol(look_.selection, 120), 1, Qt::DashLine));
            p.drawRect(qr(r).adjusted(-2, -2, 2, 2));
        }
        if (sel) {
            p.setPen(Qt::NoPen);
            p.setBrush(qcol(look_.selection));
            p.drawRect(QRectF(static_cast<qreal>(r.right() - 7), static_cast<qreal>(r.bottom() - 7),
                              7, 7));
        }
    }
    p.restore();
    if (hint_ && !present_) { // which mode: the words of the patch canvas, for the window alone
        QFont f = font();
        f.setPointSizeF(8);
        p.setFont(f);
        p.setPen(qcol(look_.weak));
        p.drawText(rect().adjusted(8, 4, -8, 0), Qt::AlignTop | Qt::AlignRight,
                   pc_->arrange ? QStringLiteral("arrange  (Ctrl+E to lock)")
                                : QStringLiteral("locked  (Ctrl+E to arrange)"));
    }
    if (flash_.active())
        QTimer::singleShot(16, this, qOverload<>(&QWidget::update));
}

// The rulers: a line with a tick at each end above and left of the sheet, and the size of the sheet
// in panel units on it ("600 px" over the top, "400 px" rotated on the left).
void PanelView::draw_rulers(QPainter &p)
{
    const Vec2 sheet = pc_->sheet_size();
    const Vec2 s0 = pc_->to_screen({0, 0}), s1 = pc_->to_screen(sheet);
    const double gap = 15, tick = 4;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(qcol(look_.dim), 1));
    const double y = static_cast<double>(s0.y) - gap, x = static_cast<double>(s0.x) - gap;
    p.drawLine(QPointF(static_cast<qreal>(s0.x), y), QPointF(static_cast<qreal>(s1.x), y));
    p.drawLine(QPointF(static_cast<qreal>(s0.x), y - tick),
               QPointF(static_cast<qreal>(s0.x), y + tick));
    p.drawLine(QPointF(static_cast<qreal>(s1.x), y - tick),
               QPointF(static_cast<qreal>(s1.x), y + tick));
    p.drawLine(QPointF(x, static_cast<qreal>(s0.y)), QPointF(x, static_cast<qreal>(s1.y)));
    p.drawLine(QPointF(x - tick, static_cast<qreal>(s0.y)),
               QPointF(x + tick, static_cast<qreal>(s0.y)));
    p.drawLine(QPointF(x - tick, static_cast<qreal>(s1.y)),
               QPointF(x + tick, static_cast<qreal>(s1.y)));
    p.setRenderHint(QPainter::TextAntialiasing, true);
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(10);
    p.setFont(f);
    p.setPen(qcol(look_.dim));
    const QString w = QStringLiteral("%1 px").arg(static_cast<int>(sheet.x));
    const QString h = QStringLiteral("%1 px").arg(static_cast<int>(sheet.y));
    p.drawText(QRectF(static_cast<qreal>(s0.x), y - 16, static_cast<qreal>(s1.x - s0.x), 14),
               Qt::AlignHCenter | Qt::AlignBottom, w);
    p.translate(x - 8, (static_cast<double>(s0.y) + static_cast<double>(s1.y)) / 2);
    p.rotate(-90);
    p.drawText(QRectF(-60, -12, 120, 14), Qt::AlignHCenter | Qt::AlignBottom, h);
    p.restore();
}

void PanelView::wheelEvent(QWheelEvent *e)
{
    // a notch zooms by 10 %; the point under the pointer stays where it is
    const double notches = e->angleDelta().y() / 120.0;
    if (notches == 0)
        return;
    pc_->zoom_at(v2(e->position()), static_cast<float>(std::pow(1.1, notches)));
    update();
    e->accept();
}

void PanelView::contextMenuEvent(QContextMenuEvent *e)
{
    // Arrange: take the widget under the pointer off the panel (nothing is created here: a widget
    // gets on the panel from the patch, with the flag On panel)
    if (!pc_->arrange || !ed_->session().can_edit())
        return;
    if (const auto *n = pc_->widget_at(v2(e->pos()))) {
        const NodeId id = n->id;
        QMenu menu(this);
        menu.addAction(QStringLiteral("Remove from panel"), this,
                       [this, id] { pc_->remove_from_panel(id); });
        menu.exec(e->globalPos());
    }
}

void PanelView::mousePressEvent(QMouseEvent *e)
{
    if (number_) {
        QLineEdit *dying = number_.release();
        dying->hide();
        dying->deleteLater();
        pc_->number_edit.reset();
    }
    pc_->press(v2(e->position()), e->button() == Qt::LeftButton);
    refresh();
}

void PanelView::mouseDoubleClickEvent(QMouseEvent *e)
{
    pc_->press(v2(e->position()), e->button() == Qt::LeftButton, true);
    refresh();
}

void PanelView::mouseMoveEvent(QMouseEvent *e)
{
    pc_->move(v2(e->position()), e->modifiers().testFlag(Qt::ShiftModifier));
    update();
}

void PanelView::mouseReleaseEvent(QMouseEvent *e)
{
    pc_->release(v2(e->position()));
    update();
}

void PanelView::open_number_editor()
{
    const NodeView *n = ed_->session().snapshot.node(*pc_->number_edit);
    if (!n || !n->panel)
        return;
    const Rect r = pc_->rect_of(*n);
    number_ = std::make_unique<QLineEdit>(this);
    const Value *st = ed_->session().widget_state(n->id);
    number_->setText(st ? QString::fromStdString(to_string(*st)) : QString());
    number_->setGeometry(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.w),
                         static_cast<int>(r.h));
    number_->show();
    number_->setFocus();
    number_->selectAll();
    connect(number_.get(), &QLineEdit::returnPressed, this, [this] {
        const std::string text = number_->text().toStdString();
        QLineEdit *dying = number_.release(); // not deleted inside its own signal
        dying->hide();
        dying->deleteLater();
        pc_->commit_number_edit(text);
        update();
    });
}

// ------------------------------------------------------------------ PanelWindow

PanelWindow::PanelWindow(PanelView *view, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , view_(view)
{
    setWindowTitle(QStringLiteral("Panel"));
    resize(720, 480);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->addWidget(view_);
    view_->set_mode_hint(true); // this window has no switch: the corner says the mode
    // Ctrl+E locks and unlocks the panel, wherever the focus is in this window
    auto *sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+E")), this);
    sc->setContext(Qt::WindowShortcut);
    connect(sc, &QShortcut::activated, this, [this] { Q_EMIT toggle_arrange_requested(); });
}

PanelView *PanelWindow::release_view()
{
    PanelView *v = view_;
    view_ = nullptr;
    if (v) {
        layout()->removeWidget(v);
        v->setParent(nullptr);
        v->set_mode_hint(false);
    }
    return v;
}

void PanelWindow::set_present(bool on)
{
    present_ = on;
    if (!view_)
        return;
    view_->set_present(on);
    view_->set_mode_hint(!on);
    if (on)
        showFullScreen();
    else
        showNormal();
}

void PanelWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F11) {
        set_present(!present_);
    } else if (e->key() == Qt::Key_Escape && present_) {
        set_present(false);
    } else {
        QWidget::keyPressEvent(e);
    }
}

void PanelWindow::closeEvent(QCloseEvent *e)
{
    // closing the window of the panel puts the panel back in the main window
    e->ignore();
    Q_EMIT attach_requested();
}

} // namespace hy::editor_widgets
