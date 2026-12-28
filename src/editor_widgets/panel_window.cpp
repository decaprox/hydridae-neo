#include "hy/editor_widgets/panel_window.hpp"
#include "hy/editor_widgets/choice_menu.hpp"
#include "hy/editor_widgets/typed_field.hpp"

#include <cmath>

#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "hy/editor_core/widgets_model.hpp"
#include "hy/editor_widgets/drawing.hpp"
#include "hy/editor_widgets/layout_aids.hpp"

#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

namespace {
constexpr double dot_step = 10; // the dots of the sheet in Arrange, panel pixels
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
    if (const auto id = std::exchange(pc_->choice_open, std::nullopt))
        if (const NodeView *n = ed_->session().snapshot.node(*id); n && n->panel)
            open_choice_menu(this, qr(pc_->rect_of(*n)).toAlignedRect(), *n, ed_->session());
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
    connect(note_.get(), &NoteEditor::content_height_changed, this, [this] {
        place_note_editor();
        update_bar(); // the bar and the dimensions follow the growing text
        update();
    });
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

namespace {
/// A side marker of a selected note and the distances of its dimensions (editor-style §4.9,
/// §4.12.4).
constexpr double marker_side = 7;
constexpr float note_beside = 26;    // the height keeps clear of the side marker
constexpr float below_note_bar = 50; // the width goes under the bar when the bar is under
constexpr int bar_gap = 6;
} // namespace

// Where the note is on the screen now: being resized, or grown by what is being written.
Rect PanelView::note_screen_rect(const NodeView &n) const
{
    Rect r = pc_->rect_of(n);
    if (const auto live = pc_->live_rect(n))
        r = *live;
    if (note_ && pc_->note_edit == n.id)
        r.h = std::max(r.h, static_cast<float>(note_->content_height()));
    return r;
}

// The format bar: over the note, or under it when there is no room above or another object is
// there.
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
    const Rect r = note_screen_rect(*n);
    const QSize bs = NoteBar::bar_size();
    const int x = std::clamp(static_cast<int>(r.x), 0, std::max(0, width() - bs.width()));
    int y = static_cast<int>(r.y) - bs.height() - bar_gap;
    const QRect above(x, y, bs.width(), bs.height());
    bool taken = y < 0;
    for (const NodeView *other : pc_->panel_nodes())
        if (!taken && other->id != n->id)
            taken = qr(pc_->rect_of(*other)).intersects(QRectF(above));
    if (taken)
        y = static_cast<int>(r.bottom()) + bar_gap;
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
    // the sheet is the whole window (owner, 2026-12-03): no margins, rulers or hatching
    p.fillRect(rect(), qcol(look_.bg));
    if (pc_->arrange) { // arranging: a grid of dots on the sheet, a step of 10 panel pixels
        const double step = dot_step * z;
        if (step >= 6) {
            p.setPen(Qt::NoPen);
            p.setBrush(qcol(look_.border));
            for (double y = sheet_r.top() + step; y < sheet_r.bottom() - 1; y += step)
                for (double x = sheet_r.left() + step; x < sheet_r.right() - 1; x += step)
                    p.drawRect(QRectF(x - 0.7, y - 0.7, 1.4, 1.4));
        }
    }
    p.save();
    p.setClipRect(QRectF(rect()));
    flash_.reset_round();
    for (const NodeView *n : pc_->panel_nodes()) {
        Rect r = pc_->rect_of(*n);
        if (const auto live = pc_->live_rect(*n))
            r = *live;
        const Value *st = ed_->session().widget_state(n->id);
        if (PanelCanvas::is_note(*n)) { // the text alone, in the colour of its tone
            if (!(note_ && pc_->note_edit == n->id))
                draw_note_text(p, *n, qr(r), look_, z);
            continue;
        }
        draw_widget(p, *n, qr(r), st, look_, z,
                    n->widget && (*n->widget == "button" || *n->widget == "message")
                        ? flash_.level(n->id.v, st)
                        : 0.0);
        // unselected objects are not marked at all; the selected one has a corner to resize by
        if (pc_->arrange && pc_->selected == n->id) {
            p.setPen(Qt::NoPen);
            p.setBrush(qcol(look_.selection));
            p.drawRect(QRectF(static_cast<qreal>(r.right() - 7), static_cast<qreal>(r.bottom() - 7),
                              7, 7));
        }
    }
    p.restore();
    draw_aids(p);
    if (const auto &d = pc_->drag; d.kind == PanelCanvas::Drag::Kind::Rubber) {
        QColor fill = qcol(look_.selection);
        fill.setAlpha(26);
        p.setBrush(fill);
        p.setPen(QPen(qcol(look_.selection), static_cast<qreal>(line_thin)));
        p.drawRect(QRectF(QPointF(static_cast<qreal>(d.start.x), static_cast<qreal>(d.start.y)),
                          QPointF(static_cast<qreal>(d.now.x), static_cast<qreal>(d.now.y)))
                       .normalized());
    }
    // which mode, for the window alone: only while arranging (owner, 2026-12-09: nothing over
    // the panel while it is locked)
    if (hint_ && !present_ && pc_->arrange) {
        QFont f = font();
        f.setPointSizeF(8);
        p.setFont(f);
        p.setPen(qcol(look_.weak));
        p.drawText(rect().adjusted(8, 4, -8, 0), Qt::AlignTop | Qt::AlignRight,
                   QStringLiteral("arrange  (%1 to lock)")
                       .arg(lock_key_.toString(QKeySequence::NativeText)));
    }
    if (flash_.active())
        QTimer::singleShot(16, this, qOverload<>(&QWidget::update));
}

// What the selection carries in Arrange (M12-06, M13): the dimensions of the object or of the whole
// group, the side markers of a note, guides and gaps while objects are dragged, and the gaps of a
// group to its neighbours.
void PanelView::draw_aids(QPainter &p)
{
    if (!pc_->arrange || present_)
        return;
    // a note being written is what is selected, whatever the selection says
    const NodeView *edited =
        pc_->note_edit ? ed_->session().snapshot.node(*pc_->note_edit) : nullptr;
    auto nodes = pc_->selected_nodes();
    if (edited && edited->panel)
        nodes = {edited};
    if (nodes.empty())
        return;
    const AidsMap map{static_cast<double>(pc_->zoom),
                      static_cast<double>(pc_->origin.x + pc_->pan.x),
                      static_cast<double>(pc_->origin.y + pc_->pan.y)};
    // where the objects are on the screen now (a drag or a resize in flight is counted)
    std::vector<Rect> shown;
    for (const NodeView *n : nodes)
        shown.push_back(PanelCanvas::is_note(*n) ? note_screen_rect(*n)
                                                 : pc_->live_rect(*n).value_or(pc_->rect_of(*n)));
    const Rect box = bounds_of(shown);
    const QRectF on_screen = qr(box);
    if (ed_->session().can_edit()) {
        if (pc_->drag.kind == PanelCanvas::Drag::Kind::Move ||
            pc_->drag.kind == PanelCanvas::Drag::Kind::Resize) {
            draw_guides(p, map, look_, pc_->move_snap().guides);
            draw_gaps(p, map, look_, pc_->move_snap().gaps);
        } else if (nodes.size() >= 2) {
            draw_gaps(p, map, look_, gaps_of(bounds_of(pc_->selected_rects()), pc_->other_rects()));
        }
    }
    const bool single_note = nodes.size() == 1 && PanelCanvas::is_note(*nodes.front());
    // a note alone is marked when it is selected on the panel (it has its markers and its bar)
    if (single_note && current_note() != nodes.front()->id)
        return;
    if (single_note) { // markers at the middle of the sides: they change the width
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(qcol(look_.bg));
        p.setPen(QPen(qcol(look_.selection), 1.5));
        for (const qreal x : {on_screen.left(), on_screen.right()})
            p.drawRect(QRectF(x - marker_side / 2, on_screen.center().y() - marker_side / 2,
                              marker_side, marker_side));
        p.restore();
    }
    const QWidget *bar =
        single_note ? static_cast<const QWidget *>(bar_) : static_cast<const QWidget *>(align_);
    const bool bar_under = !bar->isHidden() && bar->y() > on_screen.top();
    const double zoom = static_cast<double>(pc_->zoom);
    draw_object_dimensions(p, look_, on_screen, QRectF(rect()), on_screen.size() / zoom,
                           bar_under ? below_note_bar : dim_offset,
                           single_note ? note_beside : dim_offset);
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

const protocol::NodeView *PanelView::plot_at(QPointF pos) const
{
    if (pc_->arrange)
        return nullptr;
    const protocol::NodeView *n = pc_->widget_at(v2(pos));
    return n && is_plot(*n) ? n : nullptr;
}

void PanelView::wheelEvent(QWheelEvent *e)
{
    // the panel neither scrolls nor zooms (owner, 2026-12-03): the sheet is the window at 1:1;
    // a plot under the pointer zooms (X-37)
    e->accept();
    if (!pc_->arrange) // a text list scrolls its lines
        if (const protocol::NodeView *n = pc_->widget_at(v2(e->position()));
            n && is_text_list(*n)) {
            const QPoint px = e->pixelDelta();
            const double up = px.isNull() ? e->angleDelta().y() / 120.0 * 3 : px.y() / 14.0;
            scroll_text(n->id, static_cast<int>(std::round(up)));
            update();
            return;
        }
    if (const protocol::NodeView *n = plot_at(e->position())) {
        const QPoint px = e->pixelDelta();
        const bool ctrl = e->modifiers().testFlag(Qt::ControlModifier);
        const bool done = !px.isNull() && !ctrl // a touchpad pans
                              ? plots_.scroll(n->id, e->position(), QPointF(px))
                              : plots_.wheel(n->id, e->position(),
                                             px.isNull() ? e->angleDelta().y() / 120.0
                                                         : static_cast<double>(px.y()) / 40.0,
                                             ctrl, e->modifiers().testFlag(Qt::ShiftModifier));
        if (done)
            update();
    }
}

bool PanelView::event(QEvent *e)
{
    if (e->type() == QEvent::NativeGesture) { // a pinch over a plot zooms it (X-37)
        auto *g = static_cast<QNativeGestureEvent *>(e);
        if (g->gestureType() == Qt::ZoomNativeGesture)
            if (const protocol::NodeView *n = plot_at(g->position());
                n && plots_.pinch(n->id, g->position(), g->value())) {
                update();
                return true;
            }
    }
    return QWidget::event(e);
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
    if (const protocol::NodeView *n = plot_at(e->pos())) {
        plot_menu(this, e->globalPos(), *n, ed_->session(), look_);
        update();
        return;
    }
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
    setFocus(); // Esc and the arrows come here
    if (note_)  // a click anywhere else is "done"
        close_note_editor(true);
    if (number_) { // a click elsewhere: the value stays as it was
        QLineEdit *dying = number_.release();
        dying->hide();
        dying->deleteLater();
        pc_->number_edit.reset();
    }
    if (const protocol::NodeView *n = plot_at(e->position())) {
        if (e->button() == Qt::LeftButton) {
            plots_.press(n->id, e->position()); // a drag frames what to look at closer
            return;
        }
        if (e->button() == Qt::MiddleButton) { // back to following the data
            set_plot_range(n->id, std::nullopt);
            update();
            return;
        }
    }
    pc_->press(v2(e->position()), e->button() == Qt::LeftButton, false,
               e->modifiers().testFlag(Qt::ShiftModifier));
    refresh();
}

void PanelView::keyPressEvent(QKeyEvent *e)
{
    const bool shift = e->modifiers().testFlag(Qt::ShiftModifier);
    if (e->matches(QKeySequence::SelectAll)) { // the detached window has no menu to do it
        pc_->select_all();
        refresh();
        return;
    }
    switch (e->key()) {
    case Qt::Key_Escape: // nothing selected
        if (pc_->selected || !ed_->selection.empty()) {
            pc_->selected.reset();
            ed_->clear_selection();
            update();
            return;
        }
        break;
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down: { // Arrange: the selected widgets move by a unit, by ten with Shift
        if (!pc_->arrange || !ed_->session().can_edit())
            break;
        const float step = shift ? 10.0f : 1.0f;
        const float dx = e->key() == Qt::Key_Left ? -step : e->key() == Qt::Key_Right ? step : 0;
        const float dy = e->key() == Qt::Key_Up ? -step : e->key() == Qt::Key_Down ? step : 0;
        std::vector<std::pair<NodeId, std::optional<PanelPlacement>>> moves;
        for (const NodeView *n : pc_->selected_nodes())
            if (n->panel)
                moves.emplace_back(n->id, PanelPlacement{{std::max(0.0f, n->panel->pos[0] + dx),
                                                          std::max(0.0f, n->panel->pos[1] + dy)},
                                                         n->panel->size});
        if (moves.empty())
            break;
        ed_->session().set_panels(std::move(moves));
        return;
    }
    default:
        break;
    }
    QWidget::keyPressEvent(e);
}

void PanelView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (const protocol::NodeView *n = plot_at(e->position())) {
        open_plot_window(this, ed_->session(), n->id, look_); // large (owner, 2026-12-04)
        return;
    }
    pc_->press(v2(e->position()), e->button() == Qt::LeftButton, true);
    refresh();
}

void PanelView::mouseMoveEvent(QMouseEvent *e)
{
    if (plots_.move(e->position())) {
        update();
        return;
    }
    pc_->move(v2(e->position()), e->modifiers().testFlag(Qt::ShiftModifier));
    update();
}

void PanelView::mouseReleaseEvent(QMouseEvent *e)
{
    if (plots_.release()) {
        update();
        return;
    }
    pc_->release(v2(e->position()));
    refresh(); // the bars follow the selection
}

void PanelView::open_number_editor()
{
    const NodeView *n = ed_->session().snapshot.node(*pc_->number_edit);
    if (!n || !n->panel || !n->widget) {
        pc_->number_edit.reset();
        return;
    }
    const Rect r = pc_->rect_of(*n);
    auto *f = new TypedField(this);
    number_.reset(f);
    f->setObjectName(QStringLiteral("boxeditor"));
    f->setText(QString::fromStdString(typed_text(*n->widget, ed_->session().widget_state(n->id))));
    f->setGeometry(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.w),
                   static_cast<int>(r.h));
    f->show();
    f->setFocus();
    f->selectAll();
    f->on_done = [this](bool accept) {
        QLineEdit *dying = number_.release(); // not deleted inside its own event
        const std::string text = dying->text().toStdString();
        dying->hide();
        dying->deleteLater();
        if (accept)
            pc_->commit_number_edit(text);
        else
            pc_->number_edit.reset(); // Esc or a click elsewhere: the value stays as it was
        update();
    };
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
    // the lock key locks and unlocks the panel, wherever the focus is in this window
    lock_ = new QShortcut(QKeySequence(QStringLiteral("Ctrl+E")), this);
    lock_->setContext(Qt::WindowShortcut);
    connect(lock_, &QShortcut::activated, this, [this] { Q_EMIT toggle_arrange_requested(); });
}

void PanelWindow::set_lock_key(const QKeySequence &key)
{
    lock_->setKey(key);
    if (view_)
        view_->set_lock_key(key);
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
