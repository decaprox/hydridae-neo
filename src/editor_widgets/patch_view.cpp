#include "hy/editor_widgets/patch_view.hpp"
#include "hy/editor_widgets/typed_field.hpp"

#include "hy/editor_widgets/align_bar.hpp"
#include "hy/editor_widgets/drawing.hpp"
#include "hy/editor_widgets/layout_aids.hpp"

#include <algorithm>
#include <cmath>

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include "hy/editor_widgets/file_tools.hpp"
#include <QToolTip>
#include <QWheelEvent>

#include "hy/editor_widgets/palette_view.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}
Vec2 v2(QPointF p)
{
    return {static_cast<float>(p.x()), static_cast<float>(p.y())};
}
QPointF qp(Vec2 v)
{
    return {static_cast<qreal>(v.x), static_cast<qreal>(v.y)};
}
QRectF qr(const Rect &r)
{
    return {static_cast<qreal>(r.x), static_cast<qreal>(r.y), static_cast<qreal>(r.w),
            static_cast<qreal>(r.h)};
}
Mods mods_of(Qt::KeyboardModifiers m)
{
    return {m.testFlag(Qt::ShiftModifier), m.testFlag(Qt::ControlModifier),
            m.testFlag(Qt::AltModifier)};
}

std::optional<Key> key_of(int k)
{
    switch (k) {
    case Qt::Key_Delete:
        return Key::Delete;
    case Qt::Key_Backspace:
        return Key::Backspace;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return Key::Enter;
    case Qt::Key_Escape:
        return Key::Escape;
    case Qt::Key_N:
        return Key::N;
    case Qt::Key_M:
        return Key::M;
    case Qt::Key_B:
        return Key::B;
    case Qt::Key_T:
        return Key::T;
    case Qt::Key_I:
        return Key::I;
    case Qt::Key_F:
        return Key::F;
    case Qt::Key_L:
        return Key::L;
    case Qt::Key_A:
        return Key::A;
    case Qt::Key_C:
        return Key::C;
    case Qt::Key_D:
        return Key::D;
    case Qt::Key_E:
        return Key::E;
    case Qt::Key_G:
        return Key::G;
    case Qt::Key_S:
        return Key::S;
    case Qt::Key_V:
        return Key::V;
    case Qt::Key_X:
        return Key::X;
    case Qt::Key_Y:
        return Key::Y;
    case Qt::Key_Z:
        return Key::Z;
    case Qt::Key_Up:
        return Key::Up;
    case Qt::Key_Down:
        return Key::Down;
    case Qt::Key_Left:
        return Key::Left;
    case Qt::Key_Right:
        return Key::Right;
    default:
        return std::nullopt;
    }
}

} // namespace

PatchView::PatchView(Editor &editor, QWidget *parent)
    : QWidget(parent)
    , ed_(&editor)
    , canvas_(editor)
{
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 150);
    // the alignment bar over a selection of several nodes
    align_bar_ = new AlignBar(this);
    connect(align_bar_, &AlignBar::align_requested, this, [this](editor::Align how) {
        ed_->align_selection(how);
        update();
    });
    connect(align_bar_, &AlignBar::distribute_requested, this, [this](editor::Distribute how) {
        ed_->distribute_selection(how);
        update();
    });
}

void PatchView::set_theme(Theme t)
{
    look_ = Look::of(t);
    align_bar_->set_look(look_);
    update();
}

void PatchView::set_lock_key(const QKeySequence &key)
{
    lock_key_ = key;
    update(); // the corner label names it
}

void PatchView::refresh()
{
    ed_->sync();
    // what the throttling of `video` held back (06 §7: view ≤ 15/s, probe ≤ 30/s) goes out soon
    if (canvas_.video_pending() && !video_flush_armed_) {
        video_flush_armed_ = true;
        QTimer::singleShot(34, this, [this] {
            video_flush_armed_ = false;
            canvas_.flush_video();
            refresh();
        });
    }
    if (canvas_.box_edit && !box_)
        open_box_editor();
    update_align_bar();
    if (canvas_.note_edit && !note_)
        open_note_editor();
    if (canvas_.number_edit && !number_)
        open_number_editor();
    update();
}

void PatchView::open_number_editor()
{
    const NodeView *n = ed_->session().snapshot.node(*canvas_.number_edit);
    if (!n || !n->widget) {
        canvas_.number_edit.reset();
        return;
    }
    const Rect r = node_rect(*n, ed_->view);
    auto *f = new TypedField(this);
    number_.reset(f);
    f->setObjectName(QStringLiteral("boxeditor"));
    f->setText(QString::fromStdString(typed_text(*n->widget, ed_->session().widget_state(n->id))));
    f->setGeometry(static_cast<int>(r.x), static_cast<int>(r.y),
                   std::max(static_cast<int>(r.w), 60), std::max(static_cast<int>(r.h), 22));
    f->show();
    f->setFocus();
    f->selectAll();
    f->on_done = [this](bool accept) {
        QLineEdit *dying = number_.release(); // not deleted inside its own event
        const std::string text = dying->text().toStdString();
        dying->hide();
        dying->deleteLater();
        if (accept)
            canvas_.commit_number_edit(text);
        else
            canvas_.number_edit.reset(); // Esc or a click elsewhere: the value stays as it was
        setFocus();
        refresh();
    };
}

void PatchView::close_number_editor()
{
    if (!number_)
        return;
    QLineEdit *dying = number_.release();
    dying->hide();
    dying->deleteLater();
    canvas_.number_edit.reset();
}

// ------------------------------------------------------------------ painting

void PatchView::paintEvent(QPaintEvent *e)
{
    QPainter p(this);
    paint_clip_ = QRectF(e->rect());
    draw_grid(p); // the colour and the grid, from the cache
    p.setRenderHint(QPainter::Antialiasing, true);
    draw_connections(p);
    draw_nodes(p);
    update_align_bar(); // the dimensions of a group keep clear of the bar
    draw_aids(p);
    draw_flash_timer();
    draw_gestures(p);
    if (!ghost_type_.isEmpty()) { // a palette entry on its way: where it would land
        const QRectF g(
            ghost_pos_,
            QSizeF(std::max(60.0, 9.0 * static_cast<double>(ghost_type_.size()) + 12), 22));
        p.setOpacity(0.6);
        p.setBrush(qc(look_.node));
        p.setPen(QPen(qc(look_.selection), static_cast<qreal>(line_normal)));
        p.drawRect(g);
        p.setPen(qc(look_.text));
        p.drawText(g, Qt::AlignCenter, ghost_type_);
        p.setOpacity(1);
    }
    // no "locked" or "read-only" text over the canvas (owner, 2026-12-03): the run button and the
    // header of the menu say it
}

void PatchView::refresh_widgets(const std::set<NodeId> &ids)
{
    const View &v = ed_->view;
    for (const NodeId id : ids) {
        const NodeView *n = ed_->session().snapshot.node(id);
        if (!n || !n->widget)
            continue;
        const Rect r = node_rect(*n, v);
        // the widget, its @label above it and a margin for antialiasing
        const double z = static_cast<double>(v.zoom);
        update(QRectF(r.x, r.y, r.w, r.h).adjusted(-4, -18 * z - 4, 4, 4).toAlignedRect());
    }
}

void PatchView::draw_grid(QPainter &out)
{
    const View &v = ed_->view;
    const qreal dpr = devicePixelRatioF();
    const GridKey key{size(),     dpr,      v.zoom,     v.offset.x,
                      v.offset.y, look_.bg, look_.grid, look_.grid_major};
    if (grid_cache_.isNull() || !(key == grid_key_)) {
        grid_key_ = key;
        ++grid_draws_;
        grid_cache_ = QPixmap((QSizeF(size()) * dpr).toSize());
        grid_cache_.setDevicePixelRatio(dpr);
        grid_cache_.fill(qc(look_.bg));
        QPainter p(&grid_cache_);
        p.setRenderHint(QPainter::Antialiasing, true);
        draw_grid_lines(p);
    }
    out.drawPixmap(paint_clip_.topLeft(), grid_cache_,
                   QRectF(paint_clip_.topLeft() * dpr, paint_clip_.size() * dpr));
}

void PatchView::draw_grid_lines(QPainter &p)
{
    const View &v = ed_->view;
    const float step = look_.grid_step * v.zoom;
    if (step < 6)
        return; // too dense to be useful
    const Vec2 origin = v.to_screen({0, 0});
    const float x0 = std::fmod(origin.x, step * static_cast<float>(look_.grid_major_every));
    const float y0 = std::fmod(origin.y, step * static_cast<float>(look_.grid_major_every));
    p.setBrush(Qt::NoBrush);
    // one drawLines per pass: a call per antialiased line was most of the cost of drawing it
    std::vector<QLineF> lines;
    for (int pass = 0; pass < 2; ++pass) {
        const bool major = pass == 1;
        lines.clear();
        for (float x = x0 - step * static_cast<float>(look_.grid_major_every);
             x < static_cast<float>(width()); x += step) {
            const int i = static_cast<int>(std::lround((x - origin.x) / step));
            if ((i % look_.grid_major_every == 0) == major)
                lines.emplace_back(QPointF(x, 0), QPointF(x, height()));
        }
        for (float y = y0 - step * static_cast<float>(look_.grid_major_every);
             y < static_cast<float>(height()); y += step) {
            const int i = static_cast<int>(std::lround((y - origin.y) / step));
            if ((i % look_.grid_major_every == 0) == major)
                lines.emplace_back(QPointF(0, y), QPointF(width(), y));
        }
        p.setPen(QPen(qc(major ? look_.grid_major : look_.grid), static_cast<qreal>(line_thin)));
        p.drawLines(lines.data(), static_cast<int>(lines.size()));
    }
}

void PatchView::draw_connections(QPainter &p)
{
    const View &v = ed_->view;
    const auto &snap = ed_->session().snapshot;
    const float z = v.zoom;
    // the connections of the nodes being dragged follow them
    const bool moving = canvas_.drag.kind == Drag::Kind::Move;
    const auto layout = layout_connections(
        *ed_, moving ? std::set<NodeId>(ed_->selection) : std::set<NodeId>{},
        moving ? Vec2{canvas_.move_offset().x * z, canvas_.move_offset().y * z} : Vec2{},
        canvas_.resizing());
    // the wire whose end is being pulled elsewhere is not drawn where it was
    auto shown = layout;
    if (const auto &rw = canvas_.drag.rewire; rw && canvas_.drag.kind == Drag::Kind::Connect)
        std::erase_if(
            shown, [&](const ConnLayout &l) { return std::pair{l.conn->from, l.conn->to} == *rw; });
    std::vector<std::vector<Vec2>> routes;
    routes.reserve(shown.size());
    for (const ConnLayout &l : shown)
        routes.push_back(l.path);
    const auto hops = wire_hops(routes); // a level run passes over an upright one
    std::size_t index = 0;
    for (const ConnLayout &l : shown) {
        const std::vector<Hop> &over = hops[index++];
        if (!l.path.empty()) { // a wire outside the repainted area is not drawn
            float x0 = l.path[0].x, x1 = x0, y0 = l.path[0].y, y1 = y0;
            for (const Vec2 &q : l.path) {
                x0 = std::min(x0, q.x);
                x1 = std::max(x1, q.x);
                y0 = std::min(y0, q.y);
                y1 = std::max(y1, q.y);
            }
            if (!paint_clip_.intersects(QRectF(x0, y0, x1 - x0, y1 - y0).adjusted(-8, -8, 8, 8)))
                continue;
        }
        const NodeView *a = snap.node(l.conn->from.node);
        const PortType ty = l.conn->from.port < a->ports.outlets.size()
                                ? a->ports.outlets[l.conn->from.port].ty
                                : PortType::Any;
        const QColor col = qc(look_.port(ty));
        const auto &path = l.path;
        const bool selected = ed_->selected_connection &&
                              ed_->selected_connection->first == l.conn->from &&
                              ed_->selected_connection->second == l.conn->to;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(selected ? qc(look_.selection) : col,
                      static_cast<qreal>(selected ? line_heavy : line_normal)));
        p.drawPath(wire_path(path, over));
        // the arrow at the inlet
        p.setPen(Qt::NoPen);
        p.setBrush(selected ? qc(look_.selection) : col);
        const QPointF tip = qp(l.to);
        p.drawPolygon(QPolygonF{tip, tip + QPointF(-3.5, -9), tip + QPointF(3.5, -9)});
        // a selected connection shows a handle on the run that can be pulled (X-20)
        if (selected && path.size() == 4) {
            const QPointF mid((static_cast<qreal>(path[1].x) + static_cast<qreal>(path[2].x)) / 2,
                              static_cast<qreal>(path[1].y));
            p.setBrush(qc(look_.bg));
            p.setPen(QPen(qc(look_.selection), static_cast<qreal>(line_normal)));
            p.drawRect(QRectF(mid.x() - 4, mid.y() - 4, 8, 8));
        }
        // the branch point: a dot where the wires of one outlet part
        if (l.fan && path.size() >= 3) {
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(qp(path[1]), 2.5, 2.5);
        }
        // the fan-out order marker
        if (l.fan && path.size() >= 3) {
            const Vec2 s0 = path[1], e = path[2];
            const float run = std::fabs(e.x - s0.x);
            const float dx = std::min(26.0f, run / 2) * (e.x >= s0.x ? 1.0f : -1.0f);
            const QPointF at(static_cast<qreal>(s0.x + dx), static_cast<qreal>(s0.y));
            const qreal radius = 7 * std::sqrt(static_cast<double>(z));
            p.setPen(QPen(col, static_cast<qreal>(line_thin)));
            p.setBrush(qc(look_.bg));
            p.drawEllipse(at, radius, radius);
            p.setPen(qc(look_.text));
            QFont f = font();
            f.setPixelSize(std::max(7, static_cast<int>(radius * 1.2)));
            p.setFont(f);
            p.drawText(QRectF(at.x() - radius, at.y() - radius, radius * 2, radius * 2),
                       Qt::AlignCenter, QString::number(l.conn->order + 1));
        }
    }
}

void PatchView::draw_nodes(QPainter &p)
{
    const View &v = ed_->view;
    const Vec2 shift = canvas_.drag.kind == Drag::Kind::Move ? canvas_.move_offset() : Vec2{};
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    flash_.reset_round();
    const auto resizing = canvas_.resizing();
    // notes lie under everything else (06 §7): they are drawn first
    for (const bool under : {true, false})
        for (const NodeView &n : ed_->nodes()) {
            if (is_underlay(n) != under)
                continue;
            Rect r = node_rect(n, v);
            if (resizing && resizing->first == n.id)
                r = resizing->second; // drawn at the size it is being given
            if (shift.x != 0 || shift.y != 0) {
                if (ed_->selection.contains(n.id)) {
                    r.x += shift.x * v.zoom;
                    r.y += shift.y * v.zoom;
                }
            }
            const double zz = static_cast<double>(v.zoom);
            if (!paint_clip_.intersects(
                    QRectF(r.x, r.y, r.w, r.h).adjusted(-12, -18 * zz - 12, 12, 12))) {
                // outside the repainted area; a button still keeps track of its flashes
                if (n.widget && (*n.widget == "button" || *n.widget == "message"))
                    flash_.level(n.id.v, ed_->session().widget_state(n.id));
                continue;
            }
            const bool failing = n.error.has_value();
            if (n.widget) {
                // a widget shows its state in edit mode too (the reference look, 06 §7)
                const Value *st = ed_->session().widget_state(n.id);
                const VideoOverlay vo = canvas_.video_overlay(n.id);
                draw_widget(p, n, qr(r), st, look_, static_cast<double>(v.zoom),
                            (*n.widget == "button" || *n.widget == "message")
                                ? flash_.level(n.id.v, st)
                                : 0.0,
                            *n.widget == "video" ? &vo : nullptr, ed_->locked());
                if (failing) {
                    p.setBrush(Qt::NoBrush);
                    p.setPen(QPen(qc(look_.error), static_cast<qreal>(line_heavy)));
                    p.drawRect(qr(r));
                }
            } else {
                p.setBrush(qc(look_.node));
                // selection changes nothing in the object itself: it gets dimensions (draw_aids)
                p.setPen(
                    QPen(qc(failing ? look_.error : look_.frame), static_cast<qreal>(line_heavy)));
                p.drawRect(qr(r));
                if (const auto math = formula_layout(n)) {
                    // a formula shows its lines typeset, centred in the box
                    const double z = static_cast<double>(v.zoom);
                    const double em = static_cast<double>(math_em) * z;
                    const QPointF at(
                        static_cast<double>(r.x) +
                            (static_cast<double>(r.w) - static_cast<double>(math->w) * em) / 2,
                        static_cast<double>(r.y) +
                            (static_cast<double>(r.h) - static_cast<double>(math->h) * em) / 2);
                    draw_math(p, *math, at, em, qc(look_.text));
                } else {
                    p.setPen(qc(look_.text));
                    mono.setPixelSize(std::max(6, static_cast<int>(font_size * v.zoom)));
                    p.setFont(mono);
                    p.drawText(QRectF(static_cast<qreal>(r.x + pad_x * v.zoom),
                                      static_cast<qreal>(r.y), static_cast<qreal>(r.w),
                                      static_cast<qreal>(r.h)),
                               Qt::AlignVCenter | Qt::AlignLeft, QString::fromStdString(n.text));
                }
            }
            // a widget on the front panel carries a small sign of it under its lower right corner
            if (n.panel && n.widget) {
                const double u = static_cast<double>(v.zoom);
                const QRectF sign(static_cast<qreal>(r.right()) - 12 * u,
                                  static_cast<qreal>(r.bottom()) + 4 * u, 12 * u, 10 * u);
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(qc(look_.weak), static_cast<qreal>(line_thin)));
                p.drawRect(sign);
                p.drawLine(QPointF(sign.left(), sign.top() + 3 * u),
                           QPointF(sign.right(), sign.top() + 3 * u));
                p.drawLine(QPointF(sign.left() + 4 * u, sign.top() + 3 * u),
                           QPointF(sign.left() + 4 * u, sign.bottom()));
            }
            // ports: hot inlets filled, cold ones outlined, outlets filled
            for (std::size_t i = 0; i < n.ports.inlets.size(); ++i) {
                const Vec2 c = inlet_pos(r, i, n.ports.inlets.size(), v.zoom);
                const QColor col = qc(look_.port(n.ports.inlets[i].ty));
                const QRectF pr(static_cast<qreal>(c.x - port_w * v.zoom / 2),
                                static_cast<qreal>(c.y - 0.0f), static_cast<qreal>(port_w * v.zoom),
                                static_cast<qreal>(port_h * v.zoom));
                const bool hov = canvas_.hover && !canvas_.hover->is_outlet &&
                                 canvas_.hover->port == i &&
                                 ed_->nodes()[canvas_.hover->node_index].id == n.id;
                p.setPen(QPen(hov ? qc(look_.selection) : col, static_cast<qreal>(line_normal)));
                p.setBrush(n.ports.inlets[i].hot ? col : Qt::NoBrush);
                p.drawRect(pr);
            }
            for (std::size_t i = 0; i < n.ports.outlets.size(); ++i) {
                const Vec2 c = outlet_pos(r, i, n.ports.outlets.size(), v.zoom);
                const QColor col = qc(look_.port(n.ports.outlets[i].ty));
                const QRectF pr(static_cast<qreal>(c.x - port_w * v.zoom / 2),
                                static_cast<qreal>(c.y - port_h * v.zoom),
                                static_cast<qreal>(port_w * v.zoom),
                                static_cast<qreal>(port_h * v.zoom));
                const bool hov = canvas_.hover && canvas_.hover->is_outlet &&
                                 canvas_.hover->port == i &&
                                 ed_->nodes()[canvas_.hover->node_index].id == n.id;
                p.setPen(QPen(hov ? qc(look_.selection) : col, static_cast<qreal>(line_normal)));
                p.setBrush(col);
                p.drawRect(pr);
            }
            // the status under the node
            const QString status = failing    ? QString::fromStdString(*n.error)
                                   : n.status ? QString::fromStdString(*n.status)
                                              : QString();
            if (!status.isEmpty()) {
                QFont f = font();
                f.setPixelSize(std::max(6, static_cast<int>(9.5f * v.zoom)));
                p.setFont(f);
                p.setPen(failing ? qc(look_.error) : qc(look_.weak));
                qreal tx = static_cast<qreal>(r.x);
                const qreal ty = static_cast<qreal>(r.bottom() + 11 * v.zoom);
                if (failing) { // the marker of an error is a filled square: the grey has no red
                               // (M12-01)
                    const qreal m = static_cast<qreal>(5 * v.zoom);
                    p.setPen(Qt::NoPen);
                    p.setBrush(qc(look_.error));
                    p.drawRect(QRectF(tx, ty - m - static_cast<qreal>(0.5f * v.zoom), m, m));
                    p.setBrush(Qt::NoBrush);
                    p.setPen(qc(look_.error));
                    tx += m + static_cast<qreal>(3 * v.zoom);
                }
                p.drawText(QPointF(tx, ty), status);
            }
        }
}

// What the selection carries (M12-06, M13-06): its dimensions (of one node, or of the whole group),
// while nodes are dragged the guides of what they are aligned with and the gaps they would leave,
// and for a group of two or more its gaps to the neighbours.
void PatchView::draw_aids(QPainter &p)
{
    if (ed_->locked() || ed_->selection.empty())
        return;
    const auto mine = ed_->selected_rects();
    if (mine.empty())
        return;
    const bool moving = canvas_.drag.kind == Drag::Kind::Move;
    Rect bbox = bounds_of(mine);
    if (moving) {
        const Vec2 d = canvas_.move_offset();
        bbox.x += d.x;
        bbox.y += d.y;
    }
    const View &v = ed_->view;
    const AidsMap map{static_cast<double>(v.zoom), static_cast<double>(v.offset.x),
                      static_cast<double>(v.offset.y)};
    if (const auto rz = canvas_.resizing(); rz && mine.size() == 1) { // the size it is given
        bbox.w = rz->second.w / v.zoom;
        bbox.h = rz->second.h / v.zoom;
    }
    const QRectF on_screen = map.rect(bbox);
    if (ed_->session().can_edit()) {
        if (moving) {
            draw_guides(p, map, look_, canvas_.move_snap().guides);
            draw_gaps(p, map, look_, canvas_.move_snap().gaps);
        } else if (canvas_.resizing()) { // the edges and sizes it meets
            draw_guides(p, map, look_, canvas_.resize_snap().guides);
            draw_gaps(p, map, look_, canvas_.resize_snap().gaps);
        } else if (mine.size() >= 2) {
            draw_gaps(p, map, look_, gaps_of(bbox, ed_->other_rects()));
        }
    }
    // with the alignment bar under the group the width goes below the bar
    const bool bar_under = align_bar_->isVisible() && align_bar_->y() > on_screen.top();
    // a status or an error line under a selected node: the width goes below that text
    float below = bar_under ? 50.0f : dim_offset;
    for (const NodeId id : ed_->selection)
        if (const NodeView *n = ed_->session().snapshot.node(id); n && (n->error || n->status)) {
            below = std::max(below, dim_offset + 14 * v.zoom);
            break;
        }
    draw_object_dimensions(p, look_, on_screen, QRectF(rect()),
                           QSizeF(static_cast<double>(bbox.w), static_cast<double>(bbox.h)), below);
}

// The bar stands over the selection of two or more nodes (under it when there is no room above) and
// is gone while they are dragged or a text is being written.
void PatchView::update_align_bar()
{
    const bool show = canvas_.drag.kind == Drag::Kind::None && ed_->free() &&
                      ed_->selection.size() >= 2 && !box_ && !note_;
    const auto mine = show ? ed_->selected_rects() : std::vector<Rect>{};
    if (mine.size() < 2) {
        align_bar_->hide();
        return;
    }
    const View &v = ed_->view;
    const Rect b = bounds_of(mine);
    const Vec2 tl = v.to_screen({b.x, b.y});
    const QSize bs = AlignBar::bar_size();
    const double w = static_cast<double>(b.w * v.zoom), h = static_cast<double>(b.h * v.zoom);
    int y = static_cast<int>(static_cast<double>(tl.y)) - bs.height() - 8;
    if (y < 0)
        y = static_cast<int>(static_cast<double>(tl.y) + h) + 8;
    const int x = std::clamp(static_cast<int>(static_cast<double>(tl.x) + w / 2) - bs.width() / 2,
                             0, std::max(0, width() - bs.width()));
    align_bar_->set_distribute_enabled(mine.size() >= 3);
    align_bar_->move(x, y);
    align_bar_->show();
    align_bar_->raise();
}

void PatchView::draw_flash_timer()
{
    if (flash_.active())
        QTimer::singleShot(16, this, qOverload<>(&QWidget::update));
}

void PatchView::draw_gestures(QPainter &p)
{
    const Drag &d = canvas_.drag;
    if (d.kind == Drag::Kind::Rubber) {
        const QRectF r = QRectF(qp(d.start), qp(d.now)).normalized();
        QColor fill = qc(look_.selection);
        fill.setAlpha(26);
        p.setBrush(fill);
        p.setPen(QPen(qc(look_.selection), static_cast<qreal>(line_thin)));
        p.drawRect(r);
    } else if (d.kind == Drag::Kind::Connect) {
        const auto *a = ed_->session().snapshot.node(d.from.node);
        if (!a)
            return;
        const Rect ra = node_rect(*a, ed_->view);
        const auto path =
            d.from_inlet
                ? route(d.now, inlet_pos(ra, d.from.port, a->ports.inlets.size(), ed_->view.zoom),
                        0.5f, ra.x, ed_->view.zoom)
                : route(outlet_pos(ra, d.from.port, a->ports.outlets.size(), ed_->view.zoom), d.now,
                        0.5f, ra.x, ed_->view.zoom);
        QPainterPath pp(qp(path[0]));
        for (std::size_t i = 1; i < path.size(); ++i)
            pp.lineTo(qp(path[i]));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(qc(look_.selection), static_cast<qreal>(line_normal)));
        p.drawPath(pp);
    }
}

// ------------------------------------------------------------------ events

std::optional<Vec2> PatchView::mouse_over() const
{
    if (!isVisible() || !underMouse())
        return std::nullopt;
    const QPoint p = mapFromGlobal(QCursor::pos());
    if (!rect().contains(p))
        return std::nullopt;
    return Vec2{static_cast<float>(p.x()), static_cast<float>(p.y())};
}

std::optional<Vec2> PatchView::last_cursor() const
{
    if (!cursor_seen_ || !rect().contains(cursor_.toPoint()))
        return std::nullopt;
    return Vec2{static_cast<float>(cursor_.x()), static_cast<float>(cursor_.y())};
}

QString PatchView::tooltip_at(QPointF pos) const
{
    const auto &nodes = ed_->nodes();
    if (const auto p = hit_port(nodes, ed_->view, v2(pos)))
        return QString::fromStdString(port_tooltip(nodes[p->node_index], *p));
    if (const auto i = hit_node(nodes, ed_->view, v2(pos))) {
        const NodeView &n = nodes[*i];
        if (n.error)
            return QString::fromStdString(*n.error);
        if (const NodeDoc *d = ed_->session().doc_for(n.ty)) {
            QString t = QString::fromStdString(d->name + (d->args.empty() ? "" : " " + d->args));
            if (!d->description.empty())
                t += QLatin1Char('\n') + QString::fromStdString(d->description);
            return t;
        }
    }
    return {};
}

bool PatchView::event(QEvent *e)
{
    if (e->type() == QEvent::NativeGesture && ed_->locked()) { // a pinch over a plot zooms it
        auto *g = static_cast<QNativeGestureEvent *>(e);
        if (g->gestureType() == Qt::ZoomNativeGesture)
            if (const NodeView *n = plot_at(g->position());
                n && plots_.pinch(n->id, g->position(), g->value())) {
                update();
                return true;
            }
    }
    if (e->type() == QEvent::ToolTip) {
        const auto *he = static_cast<QHelpEvent *>(e);
        const QString tip = tooltip_at(he->pos());
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(he->globalPos(), tip, this);
        return true;
    }
    // a tooltip must not outlive what it was about: it goes with the mouse, the focus, the window
    switch (e->type()) {
    case QEvent::Leave:
    case QEvent::FocusOut:
    case QEvent::WindowDeactivate:
    case QEvent::Hide:
    case QEvent::MouseButtonPress:
    case QEvent::KeyPress:
    case QEvent::Wheel:
        QToolTip::hideText();
        break;
    default:
        break;
    }
    return QWidget::event(e);
}

void PatchView::open_node(NodeId id)
{
    const NodeView *n = ed_->session().snapshot.node(id);
    if (!n)
        return;
    if (is_plot(*n)) { // back to following the data
        set_plot_range(id, std::nullopt);
        update();
        return;
    }
    const bool py = n->ty == "py";
    ed_->select_only(id);
    if (n->ty == "esp32") {
        Q_EMIT firmware_requested(id);
    } else if (py) {
        Q_EMIT code_requested(id);
    } else {
        Q_EMIT entering_subpatch(); // the parent can still be pictured
        ed_->open_subpatch();
    }
    refresh();
}

const NodeView *PatchView::plot_at(QPointF pos) const
{
    const auto i = hit_node(ed_->nodes(), ed_->view, v2(pos));
    return i && is_plot(ed_->nodes()[*i]) ? &ed_->nodes()[*i] : nullptr;
}

void PatchView::mousePressEvent(QMouseEvent *e)
{
    close_number_editor(); // a click elsewhere: the value stays as it was
    if (box_)
        close_box_editor(true);
    if (note_)
        close_note_editor(true);
    setFocus();
    middle_.reset();
    // the middle button on code, a subpatch or an esp32 opens it, on a plot it resets the zoom (a
    // click; a drag pans the canvas)
    if (e->button() == Qt::MiddleButton)
        if (const auto i = hit_node(ed_->nodes(), ed_->view, v2(e->position()));
            i && (ed_->nodes()[*i].ty == "py" || ed_->nodes()[*i].ty == "p" ||
                  ed_->nodes()[*i].ty == "esp32" || is_plot(ed_->nodes()[*i])))
            middle_ = std::pair{ed_->nodes()[*i].id, e->position()};
    // a `csv`: its file, on the engine's machine or on this one (X-48)
    if (e->button() == Qt::RightButton)
        if (const auto i = hit_node(ed_->nodes(), ed_->view, v2(e->position()));
            i && ed_->nodes()[*i].ty == "csv") {
            const NodeView n = ed_->nodes()[*i]; // the snapshot may change while the menu is open
            QMenu menu(this);
            QAction *choose = menu.addAction(QStringLiteral("Choose file…"));
            QAction *reload = menu.addAction(QStringLiteral("Read again"));
            QAction *chosen = menu.exec(e->globalPosition().toPoint());
            if (chosen == choose)
                choose_csv_file(this, ed_->session(), look_, n);
            else if (chosen == reload)
                ed_->session().send_and_set(PortRef{n.id, 0}, Value::bang(), n.text);
            refresh();
            return;
        }
    if (const NodeView *n = plot_at(e->position())) { // a plot: its menu, its pan (X-37)
        if (e->button() == Qt::RightButton) {
            plot_menu(this, e->globalPosition().toPoint(), *n, ed_->session(), look_);
            update();
            return;
        }
        if (e->button() == Qt::LeftButton && ed_->locked()) {
            plots_.press(n->id, e->position());
            return;
        }
    }
    Button b = e->button() == Qt::LeftButton     ? Button::Left
               : e->button() == Qt::MiddleButton ? Button::Middle
                                                 : Button::Right;
    canvas_.press(v2(e->position()), b, mods_of(e->modifiers()));
    refresh();
}

void PatchView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (const NodeView *n = plot_at(e->position()); n && ed_->locked()) {
        open_plot_window(this, ed_->session(), n->id, look_); // large (owner, 2026-12-04)
        return;
    }
    canvas_.press(v2(e->position()), Button::Left, mods_of(e->modifiers()), true);
    refresh();
}

void PatchView::mouseMoveEvent(QMouseEvent *e)
{
    cursor_ = e->position();
    cursor_seen_ = true;
    if (plots_.move(e->position())) {
        update();
        return;
    }
    canvas_.move(v2(e->position()));
    update_cursor(e->position());
    if (canvas_.video_pending())
        refresh();
    else
        update();
}

void PatchView::update_cursor(QPointF pos)
{
    // a port catches the pointer: a crosshair says that a wire can start (or end) here
    Qt::CursorShape shape = Qt::ArrowCursor;
    const Drag &d = canvas_.drag;
    if (d.kind == Drag::Kind::Connect)
        shape = Qt::CrossCursor;
    else if (d.kind == Drag::Kind::Pan)
        shape = Qt::ClosedHandCursor;
    else if (d.kind == Drag::Kind::Resize)
        shape = Qt::SizeFDiagCursor;
    else if (d.kind == Drag::Kind::None && ed_->free()) {
        if (const auto h = canvas_.resize_handle(); h && h->contains(v2(pos)))
            shape = Qt::SizeFDiagCursor;
        else if (hit_port(ed_->nodes(), ed_->view, v2(pos)))
            shape = Qt::CrossCursor;
    }
    setCursor(shape);
}

void PatchView::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::MiddleButton && middle_) {
        const auto [id, at] = *std::exchange(middle_, std::nullopt);
        if ((e->position() - at).manhattanLength() < 4) {       // a click, not a pan
            canvas_.release(v2(e->position()), Button::Middle); // the pan that began ends
            open_node(id);
            return;
        }
    }
    if (plots_.release()) {
        update();
        return;
    }
    Button b = e->button() == Qt::LeftButton     ? Button::Left
               : e->button() == Qt::MiddleButton ? Button::Middle
                                                 : Button::Right;
    canvas_.release(v2(e->position()), b);
    update_cursor(e->position());
    refresh();
}

void PatchView::wheelEvent(QWheelEvent *e)
{
    // a notched wheel: 40 px per step (a line); a trackpad gives pixels. `up` is positive when the
    // wheel turns away from the user (or the fingers move down).
    const QPoint px = e->pixelDelta();
    const QPoint deg = e->angleDelta();
    const float up_y =
        px.isNull() ? static_cast<float>(deg.y()) / 120.0f * 40.0f : static_cast<float>(px.y());
    const float up_x =
        px.isNull() ? static_cast<float>(deg.x()) / 120.0f * 40.0f : static_cast<float>(px.x());
    const Mods m = mods_of(e->modifiers());
    if (ed_->locked()) // a text list in run mode scrolls its lines
        if (const auto i = hit_node(ed_->nodes(), ed_->view, v2(e->position()));
            i && is_text_list(ed_->nodes()[*i])) {
            scroll_text(ed_->nodes()[*i].id, static_cast<int>(std::round(up_y / 40.0f * 3)));
            update();
            return;
        }
    if (ed_->locked()) // over a plot in run mode: a mouse wheel zooms, a touchpad pans (X-37)
        if (const NodeView *n = plot_at(e->position())) {
            const bool touchpad = !px.isNull() && !m.ctrl;
            if (touchpad ? plots_.scroll(n->id, e->position(), QPointF(px))
                         : plots_.wheel(n->id, e->position(), up_y / 40.0f, m.ctrl, m.shift)) {
                update();
                return;
            }
        }
    // zoom in on "up"; the content follows the wheel when panning, so Canvas gets the opposite
    const Vec2 delta = m.ctrl ? Vec2{up_x, up_y} : Vec2{-up_x, -up_y};
    canvas_.wheel(v2(e->position()), delta, m);
    if (canvas_.video_pending())
        refresh();
    else
        update();
}

void PatchView::keyPressEvent(QKeyEvent *e)
{
    // the lock key (Settings::lock_key); in the main window its menu action takes it first
    const Qt::KeyboardModifiers mods = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier |
                                                         Qt::AltModifier | Qt::MetaModifier);
    if (!lock_key_.isEmpty() &&
        QKeyCombination(mods, static_cast<Qt::Key>(e->key())) == lock_key_[0]) {
        ed_->toggle_run_mode();
        refresh();
        return;
    }
    if (e->key() == Qt::Key_Space && ed_->locked()) {
        canvas_.space = true; // Space + drag pans a `video` widget
        return;
    }
    if (const auto k = key_of(e->key())) {
        if (canvas_.key(*k, mods_of(e->modifiers()), v2(cursor_))) {
            refresh();
            return;
        }
    }
    QWidget::keyPressEvent(e);
}

void PatchView::keyReleaseEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat())
        canvas_.space = false;
    QWidget::keyReleaseEvent(e);
}

// ------------------------------------------------------------------ the box editor

void PatchView::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasFormat(QString::fromLatin1(node_mime)) && ed_->free()) {
        ghost_type_ = QString::fromUtf8(e->mimeData()->data(QString::fromLatin1(node_mime)));
        ghost_pos_ = e->position();
        e->acceptProposedAction();
        update();
    }
}

void PatchView::dragMoveEvent(QDragMoveEvent *e)
{
    if (ghost_type_.isEmpty())
        return;
    ghost_pos_ = e->position();
    e->acceptProposedAction();
    update();
}

void PatchView::dragLeaveEvent(QDragLeaveEvent *)
{
    ghost_type_.clear(); // released outside the canvas: nothing is added
    update();
}

void PatchView::dropEvent(QDropEvent *e)
{
    const QString type = ghost_type_;
    ghost_type_.clear();
    if (type.isEmpty())
        return;
    const Vec2 p = ed_->view.to_patch(v2(e->position()));
    ed_->add_object(type.toStdString(), {std::round(p.x), std::round(p.y)});
    e->acceptProposedAction();
    refresh();
}

void PatchView::open_note_editor()
{
    const NodeView *n = ed_->session().snapshot.node(*canvas_.note_edit);
    if (!n) {
        canvas_.cancel_note_edit();
        return;
    }
    QString md;
    if (const auto it = n->attrs.find("text"); it != n->attrs.end()) {
        if (const auto *str = it->second.get_if<StringPtr>())
            md = QString::fromStdString(**str);
    } else {
        QStringList parts;
        for (const Value &a : n->args)
            parts << QString::fromStdString(to_string(a));
        md = parts.join(QLatin1Char(' '));
    }
    const Rect r = node_rect(*n, ed_->view);
    note_ = std::make_unique<NoteEditor>(md, look_, static_cast<double>(ed_->view.zoom), this);
    note_->setGeometry(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.w),
                       static_cast<int>(r.h));
    note_->show();
    note_->setFocus();
    connect(note_.get(), &NoteEditor::finished, this, [this] { close_note_editor(true); });
}

void PatchView::close_note_editor(bool accept)
{
    if (!note_)
        return;
    const std::string md = note_->markdown().toStdString();
    NoteEditor *dying = note_.release(); // not deleted inside its own key handler
    dying->hide();
    dying->deleteLater();
    if (accept)
        canvas_.commit_note_edit(md);
    else
        canvas_.cancel_note_edit();
    setFocus();
    update();
}

void PatchView::open_box_editor()
{
    const auto &be = *canvas_.box_edit;
    box_ = std::make_unique<QLineEdit>(this);
    box_->setObjectName(QStringLiteral("boxeditor"));
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    box_->setFont(mono);
    float x = 0, y = 0, w = 160;
    if (be.node) {
        if (const NodeView *n = ed_->session().snapshot.node(*be.node)) {
            const Rect r = node_rect(*n, ed_->view);
            x = r.x, y = r.y, w = std::max(r.w, 160 * ed_->view.zoom);
            box_->setText(QString::fromStdString(n->text));
        }
    } else {
        box_->setText(QString::fromStdString(be.initial));
        const Vec2 s = ed_->view.to_screen(be.patch_pos);
        x = s.x, y = s.y, w = 160 * ed_->view.zoom;
    }
    box_->setGeometry(static_cast<int>(x), static_cast<int>(y), static_cast<int>(w), 24);
    box_->show();
    box_->setFocus();
    if (!be.node && !be.initial.empty())
        box_->setCursorPosition(static_cast<int>(box_->text().size())); // "message |"
    else
        box_->selectAll();
    box_->installEventFilter(this);
    connect(box_.get(), &QLineEdit::returnPressed, this, [this] { close_box_editor(true); });
    connect(box_.get(), &QLineEdit::textChanged, this, [this] { update_suggestions(); });
    if (!sugg_) { // created once, shared by all the editors
        sig_ = new QLabel(this);
        sig_->setObjectName(QStringLiteral("signature"));
        sig_->setTextFormat(Qt::PlainText);
        sig_->hide();
        sugg_ = new QListWidget(this);
        sugg_->setObjectName(QStringLiteral("suggestions"));
        sugg_->setFocusPolicy(Qt::NoFocus);
        sugg_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sugg_->hide();
        connect(sugg_, &QListWidget::itemClicked, this, [this](QListWidgetItem *) {
            accept_suggestion();
            if (box_)
                box_->setFocus();
        });
    }
    update_suggestions();
}

// The signature of the node typed and the suggestions under the box (06 §6).
void PatchView::update_suggestions()
{
    if (!box_ || !sugg_)
        return;
    hint_ = box_hint(ed_->session().node_types, box_->text().toStdString());
    const QRect g = box_->geometry();
    int y = g.bottom() + 2;
    if (hint_.signature.empty()) {
        sig_->hide();
    } else {
        QString t = QString::fromStdString(hint_.signature);
        if (!hint_.summary.empty())
            t += QStringLiteral("  —  ") + QString::fromStdString(hint_.summary);
        sig_->setText(sig_->fontMetrics().elidedText(t, Qt::ElideRight, g.width() * 2));
        sig_->adjustSize();
        sig_->move(g.left(), y);
        sig_->raise();
        sig_->show();
        y += sig_->height() + 2;
    }
    sugg_->clear();
    for (const editor::Suggestion &s : hint_.items) {
        QString t = QString::fromStdString(s.label);
        if (!s.description.empty())
            t += QStringLiteral("  —  ") + QString::fromStdString(s.description);
        auto *it = new QListWidgetItem(t, sugg_);
        it->setData(Qt::UserRole, QString::fromStdString(s.insert));
    }
    if (hint_.items.empty()) {
        sugg_->hide();
        return;
    }
    const int rows = static_cast<int>(hint_.items.size());
    sugg_->setGeometry(g.left(), y, std::max(g.width(), 260),
                       rows * (sugg_->fontMetrics().height() + 10) + 6);
    sugg_->raise();
    sugg_->show();
}

// Tab (or a click): the chosen suggestion, else the first, replaces the word and adds a space.
void PatchView::accept_suggestion()
{
    if (!box_ || !sugg_ || hint_.items.empty())
        return;
    const int row = std::max(sugg_->currentRow(), 0);
    if (row >= static_cast<int>(hint_.items.size()))
        return;
    box_->setText(
        QString::fromStdString(hint_.head + hint_.items[static_cast<std::size_t>(row)].insert) +
        QLatin1Char(' '));
    box_->setCursorPosition(static_cast<int>(box_->text().size()));
}

bool PatchView::eventFilter(QObject *o, QEvent *e)
{
    if (o == box_.get() && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        const bool open = sugg_ && sugg_->isVisible() && sugg_->count() > 0;
        switch (k->key()) {
        case Qt::Key_Down:
        case Qt::Key_Up:
            if (open) {
                const int n = sugg_->count();
                int r = sugg_->currentRow();
                r = k->key() == Qt::Key_Down ? (r + 1) % n : (r <= 0 ? n - 1 : r - 1);
                sugg_->setCurrentRow(r);
                return true;
            }
            break;
        case Qt::Key_Tab:
            if (open) {
                accept_suggestion();
                return true;
            }
            break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (open && sugg_->currentRow() >= 0) { // a row picked with the arrows
                accept_suggestion();
                return true;
            }
            // taken here: a QLineEdit leaves Enter to its parent after `returnPressed`, and on the
            // canvas Enter edits the selected node (the parent of an autopatched one)
            close_box_editor(true);
            return true;
        case Qt::Key_Escape:
            close_box_editor(false);
            return true;
        default:
            break;
        }
    }
    return QWidget::eventFilter(o, e);
}

void PatchView::close_box_editor(bool accept)
{
    if (!box_)
        return;
    const std::string text = box_->text().toStdString();
    // Not `box_.reset()`: this runs inside the box's own `returnPressed`, and QLineEdit goes on
    // using itself (it emits `editingFinished` next); deleting it here is a use-after-free that
    // sanitizers do not see (Qt is not instrumented) but that crashes release builds.
    QLineEdit *dying = box_.release();
    dying->hide();
    dying->deleteLater();
    if (sugg_)
        sugg_->hide();
    if (sig_)
        sig_->hide();
    if (accept)
        canvas_.commit_box_edit(text);
    else
        canvas_.cancel_box_edit();
    setFocus();
    update();
}

} // namespace hy::editor_widgets
