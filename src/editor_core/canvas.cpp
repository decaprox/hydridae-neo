#include "hy/editor_core/canvas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace hy::editor {

using protocol::NodeView;

namespace {
constexpr float handle_size = 7;
}

std::optional<std::pair<NodeId, Rect>> Canvas::resizing() const
{
    if (drag.kind != Drag::Kind::Resize)
        return std::nullopt;
    const NodeView *n = ed_->session().snapshot.node(drag.node);
    if (!n)
        return std::nullopt;
    const float z = ed_->view.zoom;
    const Vec2 size = resized_size(nullptr); // what release will ask for
    Rect r = node_rect(*n, ed_->view);
    r.w = size.x * z;
    r.h = size.y * z;
    return std::pair{n->id, r};
}

Vec2 Canvas::resized_size(Snap *out) const
{
    const float z = ed_->view.zoom;
    Vec2 raw{drag.base_size.x + (drag.now.x - drag.start.x) / z,
             drag.base_size.y + (drag.now.y - drag.start.y) / z};
    if (const NodeView *n = ed_->session().snapshot.node(drag.node); n && snapping) {
        // the same guides as a move: edges to edges, and sizes to the sizes of the others
        const View unit{{0, 0}, 1};
        Rect at = node_rect(*n, unit);
        std::vector<Rect> others;
        for (const NodeView &o : ed_->nodes())
            if (o.id != n->id)
                others.push_back(node_rect(o, unit));
        const Snap s = snap_resize(at, raw, others, snap_px / z);
        raw = {raw.x + s.delta.x, raw.y + s.delta.y};
        if (out)
            *out = s;
    }
    return {std::max(std::round(raw.x), min_widget_side),
            std::max(std::round(raw.y), min_widget_side)};
}

std::optional<Rect> Canvas::resize_handle() const
{
    if (!ed_->free() || ed_->selection.size() != 1)
        return std::nullopt;
    const NodeView *n = ed_->session().snapshot.node(*ed_->selection.begin());
    if (!n || !n->widget)
        return std::nullopt;
    const auto live = resizing();
    const Rect r = live ? live->second : node_rect(*n, ed_->view);
    return Rect{r.right() - handle_size, r.bottom() - handle_size, handle_size, handle_size};
}

Vec2 Canvas::move_offset() const
{
    if (drag.kind != Drag::Kind::Move)
        return {};
    return snapped_offset(drag, nullptr);
}

// The offset of a Move drag in patch units: the pointer's own, plus the correction that snaps the
// group to the edges, centres and equal gaps of the other nodes (within `snap_px` screen pixels).
Vec2 Canvas::snapped_offset(const Drag &d, Snap *out) const
{
    const float z = ed_->view.zoom;
    const Vec2 raw{(d.now.x - d.start.x) / z, (d.now.y - d.start.y) / z};
    if (!snapping || ed_->selection.empty())
        return raw;
    const auto mine = ed_->selected_rects();
    if (mine.empty())
        return raw;
    const Snap s = snap_move(bounds_of(mine), raw, ed_->other_rects(), snap_px / z);
    if (out)
        *out = s;
    return {raw.x + s.delta.x, raw.y + s.delta.y};
}

const char *max_key_object(Key k) noexcept
{
    switch (k) {
    case Key::B:
        return "button";
    case Key::T:
        return "toggle";
    case Key::C:
        return "note";
    case Key::I:
        return "number @int 1";
    case Key::F:
        return "number";
    case Key::S:
        return "slider";
    case Key::D:
        return "knob";
    case Key::L:
        return "led";
    default:
        return nullptr;
    }
}

std::vector<ConnLayout> layout_connections(const Editor &ed, const std::set<NodeId> &moving,
                                           Vec2 shift,
                                           std::optional<std::pair<NodeId, Rect>> resized)
{
    const auto &snap = ed.session().snapshot;
    const float z = ed.view.zoom;
    const auto rect_of = [&](const NodeView &n) {
        if (resized && resized->first == n.id)
            return resized->second; // the wires follow a widget being resized
        Rect r = node_rect(n, ed.view);
        if (moving.contains(n.id))
            r.x += shift.x, r.y += shift.y;
        return r;
    };
    std::vector<std::pair<NodeId, Rect>> boxes; // what a wire goes around (not the notes)
    for (const NodeView &n : snap.nodes)
        if (!is_underlay(n))
            boxes.emplace_back(n.id, rect_of(n));
    std::map<PortRef, std::vector<const Connection *>> by_outlet;
    for (const Connection &c : snap.connections)
        by_outlet[c.from].push_back(&c);
    std::vector<ConnLayout> out;
    for (const auto &[outlet, conns] : by_outlet) {
        const NodeView *a = snap.node(outlet.node);
        if (!a)
            continue;
        const Rect ra = rect_of(*a);
        const Vec2 pa = outlet_pos(ra, outlet.port, a->ports.outlets.size(), z);
        std::vector<Vec2> ends;
        std::vector<float> lefts, bx;
        std::vector<bool> ok;
        for (const Connection *c : conns) {
            const NodeView *b = snap.node(c->to.node);
            ok.push_back(b != nullptr);
            if (!b) {
                ends.push_back(pa);
                lefts.push_back(ra.x);
                bx.push_back(pa.x);
                continue;
            }
            const Rect rb = rect_of(*b);
            const Vec2 pb = inlet_pos(rb, c->to.port, b->ports.inlets.size(), z);
            ends.push_back(pb);
            lefts.push_back(std::min(ra.x, rb.x));
            bx.push_back(pb.x);
        }
        const auto fr = fan_out_fractions(pa.x, bx);
        for (std::size_t k = 0; k < conns.size(); ++k) {
            if (!ok[k])
                continue;
            float frac = fr[k];
            const auto bend = ed.bends.find({conns[k]->from, conns[k]->to});
            if (bend != ed.bends.end()) { // bent by hand: as it was put
                frac = bend->second;
                out.push_back({conns[k], route(pa, ends[k], frac, lefts[k], z), pa, ends[k], frac,
                               conns.size() > 1});
                continue;
            }
            // around the boxes the wire does not connect
            std::vector<Rect> others;
            for (const auto &[id, r] : boxes)
                if (id != outlet.node && id != conns[k]->to.node)
                    others.push_back(r);
            out.push_back({conns[k], route_around(pa, ends[k], frac, lefts[k], z, others), pa,
                           ends[k], frac, conns.size() > 1});
        }
    }
    return out;
}

void Canvas::press(Vec2 pos, Button button, Mods mods, bool double_click)
{
    note_edit.reset();
    box_edit.reset(); // a press outside accepts or drops the editor: the view has done it already
    if (video_press(pos, button))
        return;
    if (button != Button::Left) {
        drag = {Drag::Kind::Pan, pos, pos, {}, {}, {}, ed_->view.offset};
        return;
    }
    if (ed_->locked()) {
        begin_widget_gesture(pos, double_click); // run mode: only widgets react
        return;
    }
    const auto &nodes = ed_->nodes();
    const bool edit = ed_->session().can_edit();

    if (double_click && edit) {
        if (const auto i = hit_node(nodes, ed_->view, pos)) {
            const NodeView &n = nodes[*i];
            // `p` and `py` too: their text, as every box (owner, 2026-12-04); the middle button
            // opens them (PatchView)
            if (n.widget && *n.widget == "note") {
                ed_->select_only(n.id); // a note is written in place, not as a line of text
                note_edit = n.id;
            } else {
                ed_->select_only(n.id);
                box_edit = BoxEdit{n.id, ed_->view.to_patch(pos), {}};
            }
        } else if (const auto wire = connection_at(pos)) { // into the wire (Pd, Max)
            box_edit = BoxEdit{
                std::nullopt, ed_->view.to_patch({pos.x - 10, pos.y - 10}), {}, false, *wire};
        } else {
            box_edit = BoxEdit{std::nullopt, ed_->view.to_patch(pos), {}};
        }
        return;
    }

    if (const auto h = resize_handle(); h && h->contains(pos)) {
        const NodeView *n = ed_->session().snapshot.node(*ed_->selection.begin());
        drag = {Drag::Kind::Resize, pos, pos, {}, n->id, widget_size(*n), {}};
        return;
    }
    if (ed_->free() && ed_->selected_connection) { // an end of the selected wire, pulled
        for (const ConnLayout &l : layout_connections(*ed_)) {
            if (std::pair{l.conn->from, l.conn->to} != *ed_->selected_connection)
                continue;
            const auto near = [&](Vec2 p) { return std::hypot(pos.x - p.x, pos.y - p.y) < 9; };
            if (near(l.to) || near(l.from)) {
                const bool at_inlet = near(l.to);
                // the other end stays: the wire is pulled from it
                drag = {Drag::Kind::Connect,
                        pos,
                        pos,
                        at_inlet ? l.conn->from : l.conn->to,
                        {},
                        {},
                        {},
                        !at_inlet};
                drag.rewire = std::pair{l.conn->from, l.conn->to};
                return;
            }
        }
    }
    if (ed_->free()) {
        if (const auto port = hit_port(nodes, ed_->view, pos)) {
            // a wire can be pulled from an outlet to an inlet, or from an inlet to an outlet
            drag = {Drag::Kind::Connect,
                    pos,
                    pos,
                    PortRef{nodes[port->node_index].id, static_cast<std::uint16_t>(port->port)},
                    {},
                    {},
                    {},
                    !port->is_outlet};
            return;
        }
    }
    if (const auto i = hit_node(nodes, ed_->view, pos)) {
        const NodeId id = nodes[*i].id;
        if (mods.shift)
            ed_->toggle_selected(id);
        else if (!ed_->selection.contains(id))
            ed_->select_only(id);
        else
            ed_->selected_connection.reset();
        if (ed_->free() && ed_->selection.contains(id))
            drag = {Drag::Kind::Move, pos, pos, {}, {}, {}, {}};
        return;
    }
    // a connection near the point
    for (const ConnLayout &l : layout_connections(*ed_)) {
        if (distance_to_route(pos, l.path) > conn_hit)
            continue;
        const auto key = std::pair{l.conn->from, l.conn->to};
        if ((mods.alt || mods.ctrl) &&
            ed_->free()) { // Alt/Ctrl: a branch, a new wire from the same outlet
            drag = {Drag::Kind::Connect, pos, pos, l.conn->from, {}, {}, {}, false};
            return;
        }
        if (ed_->selected_connection == key && ed_->free() && l.path.size() == 4) {
            // a selected connection: its form can be changed by pulling the horizontal run
            drag = {Drag::Kind::Bend, pos, pos, l.conn->from, {}, {}, {}, false, l.conn->to};
            return;
        }
        ed_->select_connection(l.conn->from, l.conn->to);
        return;
    }
    if (!mods.shift)
        ed_->clear_selection();
    drag = {Drag::Kind::Rubber, pos, pos, {}, {}, {}, {}};
}

std::optional<std::pair<PortRef, PortRef>> Canvas::connection_at(Vec2 pos) const
{
    for (const ConnLayout &l : layout_connections(*ed_))
        if (distance_to_route(pos, l.path) <= conn_hit)
            return std::pair{l.conn->from, l.conn->to};
    return std::nullopt;
}

bool Canvas::begin_widget_gesture(Vec2 pos, bool double_click)
{
    if (!ed_->session().can_operate())
        return false;
    const auto &nodes = ed_->nodes();
    const auto i = hit_node(nodes, ed_->view, pos);
    if (!i)
        return false;
    const NodeView &n = nodes[*i];
    if (n.widget && typed_widget(*n.widget, double_click)) {
        number_edit = n.id; // the view opens a field over it
        return true;
    }
    if (n.widget && *n.widget == "menu") {
        choice_open = n.id; // the view opens the list under it
        return true;
    }
    if (!n.widget || !mouse_driven(*n.widget))
        return false;
    const Value *state = ed_->session().widget_state(n.id);
    gesture_.emplace(*n.widget, node_rect(n, ed_->view), ed_->view.zoom, n.attrs, n.args.size(),
                     state ? *state : Value::bang(), pos);
    gesture_node_ = n.id;
    if (const auto v = gesture_->on_press())
        ed_->session().widget_input(n.id, *v);
    return true;
}

void Canvas::commit_note_edit(const std::string &markdown)
{
    const auto id = std::exchange(note_edit, std::nullopt);
    if (id && ed_->free())
        ed_->session().req(protocol::req::SetAttr{*id, "text", Value::string(markdown)});
}

void Canvas::commit_number_edit(const std::string &text)
{
    const auto id = std::exchange(number_edit, std::nullopt);
    if (!id)
        return;
    const NodeView *n = ed_->session().snapshot.node(*id);
    if (!n || !n->widget)
        return;
    if (const auto v = typed_value(*n->widget, text))
        ed_->session().widget_input(*id, *v);
}

void Canvas::move(Vec2 pos)
{
    if (video_move(pos))
        return;
    if (gesture_) {
        if (const auto v = gesture_->on_move(pos, false))
            ed_->session().widget_input(gesture_node_, *v);
    }
    hover = hit_port(ed_->nodes(), ed_->view, pos);
    switch (drag.kind) {
    case Drag::Kind::None:
        break;
    case Drag::Kind::Pan:
        ed_->view.offset = {drag.view_offset.x + pos.x - drag.start.x,
                            drag.view_offset.y + pos.y - drag.start.y};
        drag.now = pos;
        break;
    case Drag::Kind::Bend: {
        drag.now = pos;
        for (const ConnLayout &l : layout_connections(*ed_))
            if (l.conn->from == drag.from && l.conn->to == drag.bend_to) {
                const float span = l.to.y - l.from.y;
                if (span > 1)
                    ed_->bends[{drag.from, drag.bend_to}] =
                        std::clamp((pos.y - l.from.y) / span, 0.05f, 0.95f);
                break;
            }
        break;
    }
    case Drag::Kind::Move:
        drag.now = pos;
        snapped_offset(drag, &move_snap_); // the guides and gaps to draw while it goes
        break;
    case Drag::Kind::Resize:
        drag.now = pos;
        resize_snap_ = {};
        resized_size(&resize_snap_);
        break;
    default:
        drag.now = pos;
        break;
    }
}

void Canvas::release(Vec2 pos, Button button)
{
    if (video_release(pos, button))
        return;
    if (button != Button::Left && drag.kind == Drag::Kind::Pan) {
        drag = {};
        return;
    }
    if (button != Button::Left)
        return;
    if (gesture_) {
        if (const auto v = gesture_->on_release(pos))
            ed_->session().widget_input(gesture_node_, *v);
        gesture_.reset();
        return;
    }
    drag.now = pos;
    const Drag d = std::exchange(drag, {});
    switch (d.kind) {
    case Drag::Kind::Move: {
        const float z = ed_->view.zoom;
        const Vec2 raw{(pos.x - d.start.x) / z, (pos.y - d.start.y) / z};
        const Vec2 delta = snapped_offset(d, nullptr);
        // a click without a drag moves nothing; a drag that snaps back to where it was too
        if (std::fabs(raw.x) > 0.5f || std::fabs(raw.y) > 0.5f)
            ed_->move_selection(delta);
        move_snap_ = {};
        break;
    }
    case Drag::Kind::Connect: {
        const auto port = hit_port(ed_->nodes(), ed_->view, pos);
        std::optional<std::pair<PortRef, PortRef>> made;
        if (port && port->is_outlet == d.from_inlet) { // the other end must be of the other kind
            const NodeView &other = ed_->nodes()[port->node_index];
            const PortRef there{other.id, static_cast<std::uint16_t>(port->port)};
            if (other.id != d.from.node)
                made = d.from_inlet ? std::pair{there, d.from} : std::pair{d.from, there};
        }
        if (d.rewire) { // an end of a wire was moved: elsewhere, or nowhere (it goes)
            if (made == d.rewire)
                break; // back where it was
            ed_->disconnect(d.rewire->first, d.rewire->second);
            ed_->selected_connection.reset();
        }
        if (made) {
            ed_->connect(made->first, made->second);
            if (d.rewire)
                ed_->select_connection(made->first, made->second);
        }
        break;
    }
    case Drag::Kind::Resize: {
        drag = d; // `resized_size` reads the drag that has just ended
        const Vec2 size = resized_size(nullptr);
        drag = {};
        resize_snap_ = {};
        const float w = size.x, h = size.y;
        if (w != d.base_size.x || h != d.base_size.y)
            ed_->session().req(
                protocol::req::SetAttr{d.node, "size",
                                       Value::list({Value::from(static_cast<double>(w)),
                                                    Value::from(static_cast<double>(h))})});
        break;
    }
    case Drag::Kind::Rubber: {
        const Rect r{std::min(d.start.x, pos.x), std::min(d.start.y, pos.y),
                     std::fabs(pos.x - d.start.x), std::fabs(pos.y - d.start.y)};
        ed_->select_in_rect(r, true);
        break;
    }
    default:
        break;
    }
}

void Canvas::wheel(Vec2 pos, Vec2 delta, Mods mods)
{
    if (video_wheel(pos, delta, mods))
        return;
    if (mods.ctrl) {
        ed_->view.zoom_at(pos, std::exp(delta.y * 0.0025f));
    } else if (mods.shift) {
        ed_->view.offset.x -= delta.y;
    } else {
        ed_->view.offset.x -= delta.x;
        ed_->view.offset.y -= delta.y;
    }
}

// --- the `video` widget (06 §7, X-16) ---

namespace {
// not `Session::widget_input`: its local echo would stand for the widget state (the frame) until
// the node answers
void send_video_to(client::Session &s, NodeId id, Value v)
{
    s.req(protocol::req::WidgetInput{id, std::move(v)});
}
} // namespace

const NodeView *Canvas::video_at(Vec2 pos, std::pair<double, double> *size) const
{
    if (!ed_->locked() || !ed_->session().can_operate())
        return nullptr;
    const auto &nodes = ed_->nodes();
    const auto i = hit_node(nodes, ed_->view, pos);
    if (!i || !nodes[*i].widget || *nodes[*i].widget != "video")
        return nullptr;
    const Value *st = ed_->session().widget_state(nodes[*i].id);
    const auto fs = st ? frame_size(*st) : std::nullopt;
    if (!fs)
        return nullptr; // no frame yet: nothing to zoom, probe or draw on
    *size = *fs;
    return &nodes[*i];
}

bool Canvas::video_press(Vec2 pos, Button button)
{
    std::pair<double, double> fs;
    const NodeView *n = video_at(pos, &fs);
    if (!n)
        return false;
    if (button == Button::Middle || (button == Button::Left && space)) {
        video_drag_ = VideoDrag{n->id, true, pos, {}, {}, fs};
        return true;
    }
    if (button != Button::Left)
        return false;
    const auto at = videos[n->id].to_frame(pos, node_rect(*n, ed_->view), fs.first, fs.second);
    if (at)
        video_drag_ = VideoDrag{n->id, false, pos, *at, *at, fs};
    return true;
}

bool Canvas::video_move(Vec2 pos)
{
    video_cursor_ = pos;
    if (video_drag_) {
        const NodeView *n = ed_->session().snapshot.node(video_drag_->node);
        if (!n)
            return video_drag_.reset(), true;
        const Rect r = node_rect(*n, ed_->view);
        const auto [fw, fh] = video_drag_->size;
        VideoView &v = videos[n->id];
        if (video_drag_->pan) {
            v.pan({pos.x - video_drag_->last.x, pos.y - video_drag_->last.y}, r, fw, fh);
            video_drag_->last = pos;
            queue_view(n->id, video_drag_->size);
        } else {
            // the ROI corner follows the pointer, held inside the frame
            const Rect f = VideoView::fit(r, fw, fh);
            const Vec2 in{std::clamp(pos.x, f.x, f.x + f.w - 0.01f),
                          std::clamp(pos.y, f.y, f.y + f.h - 0.01f)};
            if (const auto at = v.to_frame(in, r, fw, fh))
                video_drag_->b = *at;
        }
        return true;
    }
    std::pair<double, double> fs;
    const NodeView *n = video_at(pos, &fs);
    if (!n) {
        video_hover_.reset();
        return false;
    }
    video_hover_ = n->id;
    if (const auto at = videos[n->id].to_frame(pos, node_rect(*n, ed_->view), fs.first, fs.second))
        queue_probe(n->id, *at);
    hover.reset();
    return true;
}

bool Canvas::video_release(Vec2 pos, Button button)
{
    if (!video_drag_)
        return false;
    const VideoDrag d = *video_drag_;
    if (d.pan) {
        if (button == Button::Middle || button == Button::Left)
            video_drag_.reset();
        return true;
    }
    if (button != Button::Left)
        return true;
    video_drag_.reset();
    video_move(pos); // the hover and the probe of where it ends
    const auto [fw, fh] = d.size;
    const double x0 = std::floor(std::min(d.a.x, d.b.x)), y0 = std::floor(std::min(d.a.y, d.b.y));
    const double x1 = std::min(static_cast<double>(std::ceil(std::max(d.a.x, d.b.x))), fw);
    const double y1 = std::min(static_cast<double>(std::ceil(std::max(d.a.y, d.b.y))), fh);
    if (x1 - x0 < 3 || y1 - y0 < 3)
        return true; // a click, or a rectangle under 3x3 frame pixels
    const auto i = [](double x) { return Value::from(static_cast<std::int64_t>(x)); };
    send_video_to(ed_->session(), d.node, Value::list({i(x0), i(y0), i(x1 - x0), i(y1 - y0)}));
    return true;
}

bool Canvas::video_wheel(Vec2 pos, Vec2 delta, Mods mods)
{
    std::pair<double, double> fs;
    const NodeView *n = video_at(pos, &fs);
    if (!n)
        return false;
    // `up` (the wheel away from the user) zooms in; Canvas gets it negated without Ctrl
    const float up = mods.ctrl ? delta.y : -delta.y;
    VideoView &v = videos[n->id];
    const double before = v.zoom;
    v.zoom_at(pos, std::exp(static_cast<double>(up) * 0.005), node_rect(*n, ed_->view), fs.first,
              fs.second);
    if (v.zoom != before)
        queue_view(n->id, fs);
    return true;
}

void Canvas::queue_view(NodeId id, std::pair<double, double> size)
{
    const Value v =
        Value::dict({{Symbol::intern("view"), videos[id].view_value(size.first, size.second)}});
    if (view_throttle_.allow(clock())) {
        pending_view_.reset();
        send_video_to(ed_->session(), id, v);
    } else {
        pending_view_ = {id, v};
    }
}

void Canvas::queue_probe(NodeId id, Vec2 at)
{
    const auto i = [](float x) { return Value::from(static_cast<std::int64_t>(std::floor(x))); };
    const Value v = Value::dict({{Symbol::intern("probe"), Value::list({i(at.x), i(at.y)})}});
    if (probe_throttle_.allow(clock())) {
        pending_probe_.reset();
        send_video_to(ed_->session(), id, v);
    } else {
        pending_probe_ = {id, v};
    }
}

void Canvas::flush_video()
{
    const auto now = clock();
    if (pending_view_ && view_throttle_.allow(now)) {
        const auto [id, v] = *std::exchange(pending_view_, std::nullopt);
        send_video_to(ed_->session(), id, v);
    }
    if (pending_probe_ && probe_throttle_.allow(now)) {
        const auto [id, v] = *std::exchange(pending_probe_, std::nullopt);
        send_video_to(ed_->session(), id, v);
    }
}

VideoOverlay Canvas::video_overlay(NodeId id) const
{
    VideoOverlay o;
    if (const auto it = videos.find(id); it != videos.end())
        o.view = it->second;
    if (video_hover_ == id && !(video_drag_ && video_drag_->pan))
        o.cursor = video_cursor_;
    if (video_drag_ && !video_drag_->pan && video_drag_->node == id) {
        const Vec2 a = video_drag_->a, b = video_drag_->b;
        o.roi = FrameRect{std::min(a.x, b.x), std::min(a.y, b.y), std::fabs(b.x - a.x),
                          std::fabs(b.y - a.y)};
    }
    return o;
}

bool Canvas::key(Key k, Mods mods, Vec2 cursor)
{
    const bool free = ed_->free();
    if (mods.ctrl) {
        switch (k) {
        case Key::A:
            ed_->select_all();
            return true;
        case Key::C:
            return ed_->copy();
        case Key::X:
            return ed_->cut();
        case Key::V:
            return ed_->paste();
        case Key::D:
            return ed_->duplicate();
        case Key::Z:
            return mods.shift ? ed_->redo() : ed_->undo();
        case Key::Y:
            return ed_->redo();
        case Key::S:
            return ed_->save();
        case Key::G:
            return ed_->encapsulate_selection();
        case Key::Down:
            return ed_->open_subpatch();
        case Key::Up:
            return ed_->close_subpatch();
        default:
            return false;
        }
    }
    switch (k) {
    case Key::Up:
    case Key::Down:
    case Key::Left:
    case Key::Right: { // the selection moves by a unit, by ten with Shift
        if (!free || ed_->selection.empty())
            return false;
        const float step = mods.shift ? 10.0f : 1.0f;
        ed_->move_selection({k == Key::Left    ? -step
                             : k == Key::Right ? step
                                               : 0.0f,
                             k == Key::Up     ? -step
                             : k == Key::Down ? step
                                              : 0.0f});
        return true;
    }
    case Key::Delete:
    case Key::Backspace:
        return ed_->delete_selection();
    case Key::N:
        if (!free)
            return false;
        if (ed_->selected_connection) // into the selected wire, at its middle
            for (const ConnLayout &l : layout_connections(*ed_))
                if (std::pair{l.conn->from, l.conn->to} == *ed_->selected_connection) {
                    const Vec2 mid{(l.from.x + l.to.x) / 2 - 10, (l.from.y + l.to.y) / 2 - 10};
                    box_edit = BoxEdit{std::nullopt,
                                       ed_->view.to_patch(mid),
                                       {},
                                       false,
                                       *ed_->selected_connection};
                    return true;
                }
        // the editor opens where the object will go: under the selected one (autopatch) or here
        box_edit = BoxEdit{
            std::nullopt, ed_->autopatch_place().value_or(ed_->view.to_patch(cursor)), {}, true};
        return true;
    case Key::M: // Max: `m` is a message box (typed in place), `b` a bang, `t` a toggle, `c` a note
        if (!free)
            return false;
        box_edit =
            BoxEdit{std::nullopt, ed_->autopatch_place().value_or(ed_->view.to_patch(cursor)),
                    "message ", true};
        return true;
    case Key::B:
    case Key::T:
    case Key::C:
    case Key::I:
    case Key::F:
    case Key::S:
    case Key::D:
    case Key::L: {
        if (!free)
            return false;
        const char *text = max_key_object(k);
        if (!text)
            return false;
        const Vec2 q = ed_->view.to_patch(cursor);
        return ed_->add_object(text, {std::round(q.x), std::round(q.y)}, true);
    }
    case Key::Enter:
        if (!free || ed_->selection.size() != 1)
            return false;
        box_edit = BoxEdit{*ed_->selection.begin(), {}, {}};
        return true;
    case Key::Escape:
        if (box_edit) {
            box_edit.reset();
            return true;
        }
        if (drag.kind != Drag::Kind::None) {
            drag = {};
            return true;
        }
        if (!ed_->selection.empty() || ed_->selected_connection) { // Esc: nothing selected
            ed_->clear_selection();
            return true;
        }
        return false;
    default:
        return false;
    }
}

void Canvas::commit_box_edit(const std::string &text)
{
    const auto e = std::exchange(box_edit, std::nullopt);
    if (!e)
        return;
    if (text.find_first_not_of(" \t") == std::string::npos)
        return;
    if (e->node)
        ed_->set_text(*e->node, text);
    else if (e->insert_into)
        ed_->insert_object(text, e->patch_pos, *e->insert_into);
    else
        ed_->add_object(text, {std::round(e->patch_pos.x), std::round(e->patch_pos.y)},
                        e->autopatch);
}

} // namespace hy::editor
