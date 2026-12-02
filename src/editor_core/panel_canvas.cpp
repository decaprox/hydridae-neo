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
    return {origin.x + pan.x + n.panel->pos[0] * zoom, origin.y + pan.y + n.panel->pos[1] * zoom,
            n.panel->size[0] * zoom, n.panel->size[1] * zoom};
}

Vec2 PanelCanvas::to_screen(Vec2 p) const
{
    return {origin.x + pan.x + p.x * zoom, origin.y + pan.y + p.y * zoom};
}

Vec2 PanelCanvas::to_panel(Vec2 s) const
{
    return {(s.x - origin.x - pan.x) / zoom, (s.y - origin.y - pan.y) / zoom};
}

Vec2 PanelCanvas::sheet_size() const
{
    float w = min_sheet_w, h = min_sheet_h;
    for (const NodeView *n : panel_nodes()) {
        w = std::max(w, n->panel->pos[0] + n->panel->size[0] + 2 * panel_margin);
        h = std::max(h, n->panel->pos[1] + n->panel->size[1] + 2 * panel_margin);
    }
    return {w, h};
}

void PanelCanvas::fit(Vec2 view, float margin)
{
    view_ = view;
    margin_ = margin;
    const Vec2 sheet = sheet_size();
    const float m = present ? 0 : margin, far = present ? 0 : 16;
    const float aw = std::max(1.0f, view.x - m - far), ah = std::max(1.0f, view.y - m - far);
    const float base = std::clamp(std::min(aw / sheet.x, ah / sheet.y), 0.05f, 8.0f);
    zoom = base * user_zoom;
    origin = {m + (aw - sheet.x * zoom) / 2, m + (ah - sheet.y * zoom) / 2};
}

void PanelCanvas::zoom_at(Vec2 screen, float factor)
{
    const Vec2 p = to_panel(screen); // the point of the panel under the pointer
    user_zoom = std::clamp(user_zoom * factor, 0.25f, 8.0f);
    fit(view_, margin_);
    const Vec2 now = to_screen(p);
    pan.x += screen.x - now.x;
    pan.y += screen.y - now.y;
}

std::vector<WidgetRow> PanelCanvas::widget_rows() const
{
    std::vector<WidgetRow> out;
    for (const NodeView &n : ed_->session().snapshot.nodes) {
        if (!n.widget || *n.widget == "note")
            continue;
        WidgetRow r;
        r.id = n.id;
        r.kind = *n.widget;
        r.text = n.text;
        if (const auto it = n.attrs.find("label"); it != n.attrs.end())
            r.label = to_string(it->second);
        r.on_panel = n.panel.has_value();
        out.push_back(std::move(r));
    }
    return out;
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
        // the size is in panel units: the screen distance is scaled back
        r.w =
            std::max(drag.base_size.x + (drag.now.x - drag.start.x) / zoom, min_widget_side) * zoom;
        r.h =
            std::max(drag.base_size.y + (drag.now.y - drag.start.y) / zoom, min_widget_side) * zoom;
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
            ed_->clear_selection();
            drag = {Drag::Kind::Pan, pos, pos, pan, {}, {}};
            return;
        }
        selected = n->id;
        const Rect r = rect_of(*n);
        const bool corner = pos.x >= r.right() - 8 && pos.y >= r.bottom() - 8;
        // what is selected on the panel is selected for the inspector too
        ed_->selection = {n->id};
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
    gesture_.emplace(*n->widget, rect_of(*n), zoom, n->attrs, n->args.size(),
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
    // the screen distance in panel units
    const float dx = (pos.x - d.start.x) / zoom, dy = (pos.y - d.start.y) / zoom;
    if (d.kind == Drag::Kind::Move &&
        (std::fabs(dx) * zoom > 0.5f || std::fabs(dy) * zoom > 0.5f)) {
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
    if (!ed_->session().can_edit() || !ed_->session().snapshot.scope.empty())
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
    if (!ed_->session().can_edit())
        return false;
    ed_->session().req(protocol::req::SetPanel{id, std::nullopt});
    return true;
}

} // namespace hy::editor
