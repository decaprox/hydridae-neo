#include "hy/editor_core/panel_canvas.hpp"

#include <algorithm>
#include <cmath>

namespace hy::editor {

using protocol::NodeView;

std::vector<const NodeView *> PanelCanvas::panel_nodes() const
{
    std::vector<const NodeView *> out;
    for (const NodeView &n : ed_->session().snapshot.nodes)
        if (n.panel && n.widget)
            out.push_back(&n);
    return out;
}

Rect PanelCanvas::rect_of(const NodeView &n) const
{
    return {panel_margin + n.panel->pos[0] + pan.x, panel_margin + n.panel->pos[1] + pan.y,
            n.panel->size[0], n.panel->size[1]};
}

std::optional<Rect> PanelCanvas::live_rect(const NodeView &n) const
{
    if (drag.kind == Drag::Kind::None || drag.kind == Drag::Kind::Pan || drag.node != n.id)
        return std::nullopt;
    Rect r = rect_of(n);
    if (drag.kind == Drag::Kind::Move) {
        r.x += drag.now.x - drag.start.x;
        r.y += drag.now.y - drag.start.y;
    } else {
        r.w = std::max(drag.base_size.x + drag.now.x - drag.start.x, min_widget_side);
        r.h = std::max(drag.base_size.y + drag.now.y - drag.start.y, min_widget_side);
    }
    return r;
}

Vec2 PanelCanvas::content_size() const
{
    const auto &doc = ed_->session().snapshot;
    (void)doc;
    float w = 0, h = 0;
    for (const NodeView *n : panel_nodes()) {
        w = std::max(w, n->panel->pos[0] + n->panel->size[0]);
        h = std::max(h, n->panel->pos[1] + n->panel->size[1]);
    }
    return {w + 2 * panel_margin, h + 2 * panel_margin};
}

const NodeView *PanelCanvas::hit(Vec2 pos) const
{
    const auto nodes = panel_nodes();
    for (std::size_t i = nodes.size(); i-- > 0;)
        if (rect_of(*nodes[i]).contains(pos))
            return nodes[i];
    return nullptr;
}

void PanelCanvas::press(Vec2 pos, bool left, bool double_click)
{
    if (!left) {
        drag = {Drag::Kind::Pan, pos, pos, pan, {}, {}};
        return;
    }
    const NodeView *n = hit(pos);
    if (arrange && ed_->session().can_edit()) {
        if (!n) {
            selected.reset();
            drag = {Drag::Kind::Pan, pos, pos, pan, {}, {}};
            return;
        }
        selected = n->id;
        const Rect r = rect_of(*n);
        const bool corner = pos.x >= r.right() - 8 && pos.y >= r.bottom() - 8;
        drag = {corner ? Drag::Kind::Resize : Drag::Kind::Move,
                pos,
                pos,
                {n->panel->pos[0], n->panel->pos[1]},
                {n->panel->size[0], n->panel->size[1]},
                n->id};
        return;
    }
    if (!n || !n->widget || !mouse_driven(*n->widget) || !ed_->session().can_operate())
        return;
    if (double_click && *n->widget == "number") {
        number_edit = n->id;
        return;
    }
    const Value *state = ed_->session().widget_state(n->id);
    gesture_.emplace(*n->widget, rect_of(*n), 1.0f, n->attrs, n->args.size(),
                     state ? *state : Value::bang(), pos);
    gesture_node_ = n->id;
    if (const auto v = gesture_->on_press())
        ed_->session().widget_input(n->id, *v);
}

void PanelCanvas::move(Vec2 pos, bool shift)
{
    if (gesture_) {
        if (const auto v = gesture_->on_move(pos, shift))
            ed_->session().widget_input(gesture_node_, *v);
        return;
    }
    if (drag.kind == Drag::Kind::None)
        return;
    drag.now = pos;
    if (drag.kind == Drag::Kind::Pan)
        pan = {drag.base_pos.x + pos.x - drag.start.x, drag.base_pos.y + pos.y - drag.start.y};
}

void PanelCanvas::release(Vec2 pos)
{
    if (gesture_) {
        if (const auto v = gesture_->on_release(pos))
            ed_->session().widget_input(gesture_node_, *v);
        gesture_.reset();
        return;
    }
    const Drag d = std::exchange(drag, {});
    drag.now = pos;
    const float dx = pos.x - d.start.x, dy = pos.y - d.start.y;
    if (d.kind == Drag::Kind::Move && (std::fabs(dx) > 0.5f || std::fabs(dy) > 0.5f)) {
        const NodeView *n = ed_->session().snapshot.node(d.node);
        if (n && n->panel)
            ed_->session().req(protocol::req::SetPanel{
                d.node,
                PanelPlacement{{std::round(d.base_pos.x + dx), std::round(d.base_pos.y + dy)},
                               n->panel->size}});
    } else if (d.kind == Drag::Kind::Resize) {
        const NodeView *n = ed_->session().snapshot.node(d.node);
        const float w = std::max(std::round(d.base_size.x + dx), min_widget_side);
        const float h = std::max(std::round(d.base_size.y + dy), min_widget_side);
        if (n && n->panel && (w != d.base_size.x || h != d.base_size.y))
            ed_->session().req(
                protocol::req::SetPanel{d.node, PanelPlacement{n->panel->pos, {w, h}}});
    }
}

void PanelCanvas::commit_number_edit(const std::string &text)
{
    const auto id = std::exchange(number_edit, std::nullopt);
    if (!id)
        return;
    char *end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end != text.c_str() && *end == '\0')
        ed_->session().widget_input(*id, Value::from(v));
}

bool PanelCanvas::put_on_panel(NodeId id)
{
    if (!arrange || !ed_->session().can_edit() || !ed_->session().snapshot.scope.empty())
        return false;
    const NodeView *n = ed_->session().snapshot.node(id);
    if (!n || !n->widget || n->panel)
        return false;
    const Vec2 size = widget_size(*n);
    ed_->session().place_on_panel(id, {size.x, size.y});
    return true;
}

bool PanelCanvas::remove_from_panel(NodeId id)
{
    if (!arrange || !ed_->session().can_edit())
        return false;
    ed_->session().req(protocol::req::SetPanel{id, std::nullopt});
    return true;
}

bool PanelCanvas::new_widget(const std::string &kind)
{
    if (!arrange || !ed_->session().can_edit() || !ed_->session().snapshot.scope.empty())
        return false;
    const Vec2 size = widget_default_size(kind, {}, {});
    if (size.x == 0)
        return false;
    ed_->session().request(protocol::req::CreateNode{kind, {0, 0}},
                           client::Pending{client::Pending::Kind::OnPanel, {size.x, size.y}});
    return true;
}

} // namespace hy::editor
