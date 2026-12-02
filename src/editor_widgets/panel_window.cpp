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

#include "hy/editor_core/widgets_model.hpp"
#include "hy/editor_widgets/layout_aids.hpp"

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
    , bar_(new NoteBar(this))
    , align_(new AlignBar(this))
{
    setMinimumSize(240, 160);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    // the format bar of a note: the size of the paragraph, the tone, the bin
    connect(bar_, &NoteBar::size_chosen, this, [this](int step) {
        if (note_)
            note_->set_size(step); // the paragraph being written
        else if (const auto id = current_note())
            pc_->set_note_size(*id, step); // the title of the note
        refresh();
    });
    connect(bar_, &NoteBar::tone_chosen, this, [this](const QString &tone) {
        if (const auto id = current_note())
            pc_->set_note_tone(*id, tone.toStdString());
        if (note_)
            note_->set_tone(tone);
        update_bar();
    });
    // the alignment bar of a group of two or more
    connect(align_, &AlignBar::align_requested, this, [this](editor::Align how) {
        pc_->align_selection(how);
        update();
    });
    connect(align_, &AlignBar::distribute_requested, this, [this](editor::Distribute how) {
        pc_->distribute_selection(how);
        update();
    });
    connect(bar_, &NoteBar::delete_requested, this, [this] {
        const auto id = current_note();
        close_note_editor(false);
        if (id)
            pc_->delete_node(*id);
        refresh();
    });
}

void PanelView::set_look(const Look &look)
{
    look_ = look;
    bar_->set_look(look);
    align_->set_look(look);
    update();
}

void PanelView::set_present(bool on)
{
    present_ = on;
    pc_->present = on;
    if (on) {
        close_note_editor(true);
        pc_->arrange = false;
        pc_->selected.reset();
    }
    fit();
    update_bar(); // no bar while presenting
    update_align_bar();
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
    pc_->poll(); // a note the user has just made is opened for writing
    if (pc_->number_edit && !number_)
        open_number_editor();
    if (pc_->note_edit && !note_)
        open_note_editor();
    fit_notes();
    place_note_editor();
    update_bar();
    update_align_bar();
    update();
}

// ------------------------------------------------------------------ notes (M12-05)

std::optional<NodeId> PanelView::current_note() const
{
    if (pc_->note_edit)
        return pc_->note_edit;
    if (pc_->arrange && pc_->selected)
        if (const auto *n = ed_->session().snapshot.node(*pc_->selected);
            n && PanelCanvas::is_note(*n))
            return pc_->selected;
    return std::nullopt;
}

void PanelView::open_note_editor()
{
    const NodeView *n = ed_->session().snapshot.node(*pc_->note_edit);
    if (!n) {
        pc_->cancel_note_edit();
        return;
    }
    if (!n->panel)
        return; // a note made a moment ago: its place is on its way
    const Rect r = pc_->rect_of(*n);
    note_ = std::make_unique<NoteEditor>(QString::fromStdString(note_markdown(*n)), look_,
                                         static_cast<double>(pc_->zoom), this, true,
                                         QString::fromStdString(note_tone(*n)));
    note_->setGeometry(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.w),
                       static_cast<int>(r.h));
    note_->show();
    note_->setFocus();
    connect(note_.get(), &NoteEditor::finished, this, [this] { close_note_editor(true); });
    connect(note_.get(), &NoteEditor::content_height_changed, this,
            [this] { place_note_editor(); });
    place_note_editor();
}

void PanelView::place_note_editor()
{
    if (!note_ || !pc_->note_edit)
        return;
    const NodeView *n = ed_->session().snapshot.node(*pc_->note_edit);
    if (!n || !n->panel)
        return;
    // the editor has the place of the note and grows downwards with the text
    const Rect r = pc_->rect_of(*n);
    note_->setGeometry(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.w),
                       std::max(static_cast<int>(r.h), note_->content_height()));
}

void PanelView::close_note_editor(bool commit)
{
    if (!note_)
        return;
    const QString md = note_->markdown();
    NoteEditor *dying = note_.release(); // not deleted inside its own key handler
    dying->hide();
    dying->deleteLater();
    if (commit && pc_->note_edit) {
        const NodeView *n = ed_->session().snapshot.node(*pc_->note_edit);
        // the height of the text as it will be drawn there: what the panel keeps from now on
        const double w = n && n->panel ? static_cast<double>(n->panel->size[0]) : note_width;
        pc_->commit_note_edit(md.toStdString(), static_cast<float>(note_text_height(md, w)));
    } else {
        pc_->cancel_note_edit();
    }
    setFocus();
    update_bar();
    update();
}

// The notes whose height must follow their text (put on the panel, resized, a size chosen).
void PanelView::fit_notes()
{
    // a note put on the panel from elsewhere (the flag of the Widgets window or of the inspector)
    // has the default size: its height follows its text from the first moment
    for (const NodeView *n : pc_->panel_nodes())
        if (PanelCanvas::is_note(*n) && n->panel->size[0] == note_width &&
            n->panel->size[1] == note_line_height)
            pc_->fit_requests.insert(n->id);
    const std::set<NodeId> todo = pc_->fit_requests;
    for (const NodeId id : todo) {
        const NodeView *n = ed_->session().snapshot.node(id);
        if (!n || !PanelCanvas::is_note(*n)) {
            pc_->fit_requests.erase(id);
            pc_->fit_text.erase(id);
            pc_->fit_width.erase(id);
            continue;
        }
        // wait for what the request is about to be in the snapshot (the engine answers a moment
        // later)
        if (const auto t = pc_->fit_text.find(id);
            t != pc_->fit_text.end() && note_markdown(*n) != t->second)
            continue;
        if (const auto wd = pc_->fit_width.find(id);
            wd != pc_->fit_width.end() && n->panel && n->panel->size[0] != wd->second)
            continue;
        if (!n->panel || (note_ && pc_->note_edit == id))
            continue; // not placed yet, or the user is writing: it is measured when done
        const float h = static_cast<float>(note_text_height(
            QString::fromStdString(note_markdown(*n)), static_cast<double>(n->panel->size[0])));
        if (std::fabs(h - n->panel->size[1]) > 0.5f && ed_->session().can_edit())
            ed_->session().req(
                protocol::req::SetPanel{id, PanelPlacement{n->panel->pos, {n->panel->size[0], h}}});
        pc_->fit_requests.erase(id);
        pc_->fit_text.erase(id);
        pc_->fit_width.erase(id);
    }
}

// The format bar: over the note, or under it when there is no room above.
void PanelView::update_bar()
{
    const auto id = current_note();
    const NodeView *n = id ? ed_->session().snapshot.node(*id) : nullptr;
    if (!n || !n->panel || present_) {
        bar_->hide();
        return;
    }
    const std::string md = note_markdown(*n);
    bar_->set_state(note_ ? note_->size() : note_size_of_level(note_heading_level(md)),
                    QString::fromStdString(note_tone(*n)));
    Rect r = pc_->rect_of(*n);
    if (const auto live = pc_->live_rect(*n))
        r = *live;
    const QSize bs = NoteBar::bar_size();
    const double h =
        note_ ? std::max(static_cast<double>(r.h), static_cast<double>(note_->content_height()))
              : static_cast<double>(r.h);
    int y = static_cast<int>(r.y) - bs.height() - 6;
    if (y < 0)
        y = static_cast<int>(static_cast<double>(r.y) + h) + 6;
    const int x = std::clamp(static_cast<int>(r.x), 0, std::max(0, width() - bs.width()));
    bar_->move(x, y);
    bar_->show();
    bar_->raise();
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
        const bool is_note = PanelCanvas::is_note(*n);
        const Value *st = ed_->session().widget_state(n->id);
        if (is_note) { // the text alone, in the colour of its tone (no frame, no fill)
            if (!(note_ && pc_->note_edit == n->id))
                draw_note_text(p, *n, qr(r), look_, z);
        } else {
            draw_widget(p, *n, qr(r), st, look_, z, sel,
                        n->widget && (*n->widget == "button" || *n->widget == "message")
                            ? flash_.level(n->id.v, st)
                            : 0.0);
        }
        if (is_note && sel) { // a selected note: a frame of 1.5 px, markers at the sides, the width
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(qcol(look_.selection), 1.5));
            p.drawRect(qr(r));
            for (const bool at_left : {true, false}) {
                const QRectF m(static_cast<qreal>(at_left ? r.x : r.right()) - 4,
                               static_cast<qreal>(r.y + r.h / 2) - 4, 8, 8);
                p.setBrush(qcol(look_.bg));
                p.drawRect(m);
            }
            QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
            f.setPixelSize(11);
            f.setBold(true);
            p.setFont(f);
            const QString chip =
                QStringLiteral("%1 px").arg(static_cast<int>(std::lround(r.w / pc_->zoom)));
            const QFontMetrics fm(f);
            const QRectF cr(static_cast<qreal>(r.right()) + 12,
                            static_cast<qreal>(r.y + r.h / 2) - 9, fm.horizontalAdvance(chip) + 16,
                            18);
            p.setPen(Qt::NoPen);
            p.setBrush(qcol(look_.selection));
            p.drawRect(cr);
            p.setPen(qcol(look_.bg));
            p.drawText(cr, Qt::AlignCenter, chip);
        } else if (pc_->arrange &&
                   !sel) { // every widget shows its frame, so that it can be grabbed
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(qcol(look_.selection, 120), 1, Qt::DashLine));
            p.drawRect(qr(r).adjusted(-2, -2, 2, 2));
        }
        if (sel && !is_note) {
            p.setPen(Qt::NoPen);
            p.setBrush(qcol(look_.selection));
            p.drawRect(QRectF(static_cast<qreal>(r.right() - 7), static_cast<qreal>(r.bottom() - 7),
                              7, 7));
        }
    }
    p.restore();
    draw_aids(p);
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

// The aids of alignment on the panel (M12-06), in Arrange: guides and gaps while a group is
// dragged, a frame and the gaps to the neighbours for a group of two or more, the chip with the
// size.
void PanelView::draw_aids(QPainter &p)
{
    if (!pc_->arrange || !ed_->session().can_edit() || present_)
        return;
    const auto nodes = pc_->selected_nodes();
    if (nodes.empty())
        return;
    const Rect units = bounds_of(pc_->selected_rects());
    const AidsMap map{static_cast<double>(pc_->zoom),
                      static_cast<double>(pc_->origin.x + pc_->pan.x),
                      static_cast<double>(pc_->origin.y + pc_->pan.y)};
    // where the group is on the screen now (a drag in flight is counted)
    std::vector<Rect> shown;
    for (const NodeView *n : nodes)
        shown.push_back(pc_->live_rect(*n).value_or(pc_->rect_of(*n)));
    const QRectF on_screen = qr(bounds_of(shown));
    const bool moving = pc_->drag.kind == PanelCanvas::Drag::Kind::Move;
    if (moving) {
        draw_guides(p, map, look_, pc_->move_snap().guides);
        draw_gaps(p, map, look_, pc_->move_snap().gaps);
    } else if (nodes.size() >= 2) {
        draw_gaps(p, map, look_, gaps_of(units, pc_->other_rects()));
    }
    if (nodes.size() >= 2) {
        draw_group_frame(p, look_, on_screen);
        draw_size_chip(p, look_, on_screen, QString::fromStdString(size_label(units)),
                       QRectF(rect()));
    } else if (!PanelCanvas::is_note(*nodes.front())) { // a note has its own chip: its width
        draw_size_chip(p, look_, on_screen, QString::fromStdString(size_label(units)),
                       QRectF(rect()));
    }
}

// The bar over a group of two or more (under it when there is no room above); not while it is
// dragged.
void PanelView::update_align_bar()
{
    const auto nodes = pc_->selected_nodes();
    const bool show = pc_->arrange && ed_->session().can_edit() && !present_ && nodes.size() >= 2 &&
                      pc_->drag.kind == PanelCanvas::Drag::Kind::None && !note_ && !number_;
    if (!show) {
        align_->hide();
        return;
    }
    std::vector<Rect> shown;
    for (const NodeView *n : nodes)
        shown.push_back(pc_->rect_of(*n));
    const Rect b = bounds_of(shown);
    const QSize bs = AlignBar::bar_size();
    int y = static_cast<int>(b.y) - bs.height() - 8;
    if (y < 0)
        y = static_cast<int>(b.bottom()) + 8;
    const int x = std::clamp(static_cast<int>(b.x + b.w / 2) - bs.width() / 2, 0,
                             std::max(0, width() - bs.width()));
    align_->set_distribute_enabled(nodes.size() >= 3);
    align_->move(x, y);
    align_->show();
    align_->raise();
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

QStringList PanelView::context_actions(const QPoint &pos) const
{
    // Arrange: take the widget under the pointer off the panel (nothing is created here: a widget
    // gets on the panel from the patch, with the flag On panel)
    if (pc_->arrange && ed_->session().can_edit() && pc_->widget_at(v2(pos)))
        return {QStringLiteral("Remove from panel")};
    return {};
}

void PanelView::contextMenuEvent(QContextMenuEvent *e)
{
    if (context_actions(e->pos()).isEmpty())
        return;
    const NodeId id = pc_->widget_at(v2(e->pos()))->id;
    QMenu menu(this);
    menu.addAction(QStringLiteral("Remove from panel"), this,
                   [this, id] { pc_->remove_from_panel(id); });
    menu.exec(e->globalPos());
}

void PanelView::mousePressEvent(QMouseEvent *e)
{
    if (note_) // a click anywhere else is "done"
        close_note_editor(true);
    if (number_) {
        QLineEdit *dying = number_.release();
        dying->hide();
        dying->deleteLater();
        pc_->number_edit.reset();
    }
    pc_->press(v2(e->position()), e->button() == Qt::LeftButton, false,
               e->modifiers().testFlag(Qt::ShiftModifier));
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
