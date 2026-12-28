#include "hy/editor_core/panel_canvas.hpp"

#include <algorithm>
#include <cmath>

namespace hy::editor {

using protocol::NodeView;

std::vector<const NodeView *> PanelCanvas::panel_nodes() const
{
    std::vector<const NodeView *> out;
    for (const bool under : {true, false}) // notes first: they lie under everything else
        for (const NodeView &n : ed_->session().snapshot.nodes)
            if (n.panel && n.widget && is_note(n) == under)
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
    // the sheet is the whole window (owner, 2026-12-03), and wider or taller where widgets lie
    // beyond it
    float w = view_.x > 0 ? view_.x / zoom : min_sheet_w;
    float h = view_.y > 0 ? view_.y / zoom : min_sheet_h;
    for (const NodeView *n : panel_nodes()) {
        w = std::max(w, n->panel->pos[0] + n->panel->size[0] + panel_margin);
        h = std::max(h, n->panel->pos[1] + n->panel->size[1] + panel_margin);
    }
    return {w, h};
}

void PanelCanvas::fit(Vec2 view, float margin)
{
    view_ = view;
    margin_ = margin;
    // 1:1 from the top left corner of the window; the wheel zooms on top of that
    zoom = std::clamp(user_zoom, 0.25f, 8.0f);
    origin = {0, 0};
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
        if (!n.widget)
            continue;
        WidgetRow r;
        r.id = n.id;
        r.kind = *n.widget;
        r.text = is_note(n) ? note_title(n) : n.text;
        if (const auto it = n.attrs.find("label"); it != n.attrs.end())
            r.label = to_string(it->second);
        r.on_panel = n.panel.has_value();
        out.push_back(std::move(r));
    }
    return out;
}

std::optional<Rect> PanelCanvas::live_rect(const NodeView &n) const
{
    if (drag.kind == Drag::Kind::None || drag.kind == Drag::Kind::Pan ||
        drag.kind == Drag::Kind::Rubber)
        return std::nullopt;
    if (drag.kind == Drag::Kind::Move) {
        // the whole group goes with the one that was grabbed
        const bool carried =
            n.id == drag.node || (ed_->selection.size() > 1 && ed_->selection.contains(drag.node) &&
                                  ed_->selection.contains(n.id));
        if (!carried)
            return std::nullopt;
        const Vec2 d = snapped_offset(drag, nullptr);
        Rect r = rect_of(n);
        r.x += d.x * zoom;
        r.y += d.y * zoom;
        return r;
    }
    if (drag.node != n.id)
        return std::nullopt;
    Rect r = rect_of(n);
    if (drag.kind == Drag::Kind::WidthLeft || drag.kind == Drag::Kind::WidthRight) {
        // a note: the side markers change the width, in panel units; the left one moves the left
        // edge
        const float dx = (drag.now.x - drag.start.x) / zoom;
        const bool left = drag.kind == Drag::Kind::WidthLeft;
        const float w = std::max(drag.base_size.x + (left ? -dx : dx), note_min_width);
        r.w = w * zoom;
        if (left)
            r.x = to_screen({drag.base_pos.x + drag.base_size.x - w, 0}).x;
    } else {
        // the size is in panel units: the screen distance is scaled back
        const Vec2 s = resized_size(nullptr);
        r.w = s.x * zoom;
        r.h = s.y * zoom;
    }
    return r;
}

Vec2 PanelCanvas::resized_size(Snap *out) const
{
    Vec2 raw{drag.base_size.x + (drag.now.x - drag.start.x) / zoom,
             drag.base_size.y + (drag.now.y - drag.start.y) / zoom};
    if (snapping) { // edges to edges, sizes to sizes (owner, 2026-12-04)
        std::vector<Rect> others;
        for (const NodeView *n : panel_nodes())
            if (n->id != drag.node)
                others.push_back(
                    {n->panel->pos[0], n->panel->pos[1], n->panel->size[0], n->panel->size[1]});
        const Snap s =
            snap_resize({drag.base_pos.x, drag.base_pos.y, drag.base_size.x, drag.base_size.y}, raw,
                        others, snap_px / zoom);
        raw = {raw.x + s.delta.x, raw.y + s.delta.y};
        if (out)
            *out = s;
    }
    return {std::max(std::round(raw.x), min_widget_side),
            std::max(std::round(raw.y), min_widget_side)};
}

std::vector<const NodeView *> PanelCanvas::moving_nodes() const
{
    std::vector<const NodeView *> out;
    for (const NodeView *n : panel_nodes())
        if (n->id == drag.node ||
            (ed_->selection.size() > 1 && ed_->selection.contains(drag.node) &&
             ed_->selection.contains(n->id)))
            out.push_back(n);
    return out;
}

// The offset of a Move drag in panel units, with the correction that snaps the group to the edges,
// centres and equal gaps of the other objects (within `snap_px` screen pixels).
Vec2 PanelCanvas::snapped_offset(const Drag &d, Snap *out) const
{
    const Vec2 raw{(d.now.x - d.start.x) / zoom, (d.now.y - d.start.y) / zoom};
    if (!snapping)
        return raw;
    std::vector<Rect> mine, others;
    for (const NodeView *n : panel_nodes()) {
        const Rect r{n->panel->pos[0], n->panel->pos[1], n->panel->size[0], n->panel->size[1]};
        const bool carried =
            n->id == d.node || (ed_->selection.size() > 1 && ed_->selection.contains(d.node) &&
                                ed_->selection.contains(n->id));
        (carried ? mine : others).push_back(r);
    }
    if (mine.empty())
        return raw;
    const Snap s = snap_move(bounds_of(mine), raw, others, snap_px / zoom);
    if (out)
        *out = s;
    return {raw.x + s.delta.x, raw.y + s.delta.y};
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

void PanelCanvas::press(Vec2 pos, bool left, bool double_click, bool shift)
{
    if (!left) {
        drag = {Drag::Kind::Pan, pos, pos, pan, {}, {}};
        return;
    }
    const NodeView *n = hit(pos);
    if (arrange && ed_->session().can_edit()) {
        if (double_click) { // a double click writes a note: a new one on the bare sheet, or this
                            // one
            if (n && is_note(*n)) {
                selected = n->id;
                ed_->selection = {n->id};
                note_edit = n->id;
                return;
            }
            if (!n) {
                new_note_at(pos);
                return;
            }
        }
        if (selected) // the side markers of the selected note change its width
            if (const NodeView *sel = ed_->session().snapshot.node(*selected);
                sel && sel->panel && is_note(*sel))
                for (const bool at_left : {true, false})
                    if (note_marker(*sel, at_left).contains(pos)) {
                        drag = {at_left ? Drag::Kind::WidthLeft : Drag::Kind::WidthRight,
                                pos,
                                pos,
                                {sel->panel->pos[0], sel->panel->pos[1]},
                                {sel->panel->size[0], sel->panel->size[1]},
                                sel->id};
                        return;
                    }
        if (!n) {
            if (!shift) { // with Shift the frame adds to the selection
                selected.reset();
                ed_->clear_selection();
            }
            drag = {Drag::Kind::Rubber, pos, pos, {}, {}, {}};
            return;
        }
        if (shift) { // add to the selection or take out: no drag
            if (!ed_->selection.erase(n->id))
                ed_->selection.insert(n->id);
            sync_selected();
            return;
        }
        selected = n->id;
        const Rect r = rect_of(*n);
        // a note has no corner: its height follows the text, the markers change its width
        const bool corner = !is_note(*n) && pos.x >= r.right() - 8 && pos.y >= r.bottom() - 8;
        // what is selected on the panel is selected for the inspector too; a member of a group
        // that is grabbed keeps the group (it is dragged together)
        if (!(ed_->selection.size() > 1 && ed_->selection.contains(n->id)))
            ed_->selection = {n->id};
        drag = {corner ? Drag::Kind::Resize : Drag::Kind::Move,
                pos,
                pos,
                {n->panel->pos[0], n->panel->pos[1]},
                {n->panel->size[0], n->panel->size[1]},
                n->id};
        return;
    }
    if (n && n->widget && typed_widget(*n->widget, double_click) && ed_->session().can_operate()) {
        number_edit = n->id; // the view opens a field over it
        return;
    }
    if (n && n->widget && *n->widget == "menu" && ed_->session().can_operate()) {
        choice_open = n->id; // the view opens the list under it
        return;
    }
    if (!n || !n->widget || !mouse_driven(*n->widget) || !ed_->session().can_operate())
        return;
    const Value *state = ed_->session().widget_state(n->id);
    gesture_.emplace(*n->widget, rect_of(*n), zoom, n->attrs, n->args.size(),
                     state ? *state : Value::bang(), pos);
    gesture_node_ = n->id;
    if (const auto v = gesture_->on_press())
        ed_->session().widget_input(n->id, *v);
}

void PanelCanvas::sync_selected()
{
    const auto nodes = selected_nodes();
    selected = nodes.empty() ? std::nullopt : std::optional<NodeId>(nodes.back()->id);
}

void PanelCanvas::select_all()
{
    if (!arrange || !ed_->session().can_edit())
        return;
    ed_->clear_selection();
    for (const NodeView *n : panel_nodes())
        ed_->selection.insert(n->id);
    sync_selected();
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
    // Pan: nothing; the sheet is fixed to the window (owner, 2026-12-03)
    if (drag.kind == Drag::Kind::Move)
        snapped_offset(drag, &move_snap_); // the guides and gaps to draw while it goes
    if (drag.kind == Drag::Kind::Resize) {
        move_snap_ = {};
        resized_size(&move_snap_); // the edges and sizes it meets, drawn as a move's
    }
}

void PanelCanvas::release(Vec2 pos)
{
    if (gesture_) {
        if (const auto v = gesture_->on_release(pos))
            ed_->session().widget_input(gesture_node_, *v);
        gesture_.reset();
        return;
    }
    Drag d = std::exchange(drag, {});
    d.now = pos;
    // the screen distance in panel units
    const float dx = (pos.x - d.start.x) / zoom, dy = (pos.y - d.start.y) / zoom;
    if (d.kind == Drag::Kind::Move) {
        if (std::fabs(dx) * zoom > 0.5f || std::fabs(dy) * zoom > 0.5f) {
            const Vec2 delta = snapped_offset(d, nullptr);
            drag = d; // `moving_nodes` reads the drag that has just ended
            std::vector<std::pair<NodeId, std::optional<PanelPlacement>>> items;
            for (const NodeView *n : moving_nodes())
                items.emplace_back(n->id, PanelPlacement{{std::round(n->panel->pos[0] + delta.x),
                                                          std::round(n->panel->pos[1] + delta.y)},
                                                         n->panel->size});
            drag = {};
            ed_->session().set_panels(std::move(items)); // a group moves in one step of undo
        }
        move_snap_ = {};
    } else if (d.kind == Drag::Kind::Rubber) { // what the frame touches, as in the patch
        const Rect f{std::min(d.start.x, pos.x), std::min(d.start.y, pos.y),
                     std::fabs(pos.x - d.start.x), std::fabs(pos.y - d.start.y)};
        for (const NodeView *n : panel_nodes()) {
            const Rect b = rect_of(*n);
            if (b.x <= f.right() && b.right() >= f.x && b.y <= f.bottom() && b.bottom() >= f.y)
                ed_->selection.insert(n->id);
        }
        sync_selected();
    } else if (d.kind == Drag::Kind::WidthLeft || d.kind == Drag::Kind::WidthRight) {
        const NodeView *n = ed_->session().snapshot.node(d.node);
        const bool left = d.kind == Drag::Kind::WidthLeft;
        const float w = std::max(std::round(d.base_size.x + (left ? -dx : dx)), note_min_width);
        const float x = left ? d.base_pos.x + d.base_size.x - w : d.base_pos.x;
        if (n && n->panel && (w != d.base_size.x)) {
            ed_->session().req(protocol::req::SetPanel{
                d.node, PanelPlacement{{x, n->panel->pos[1]}, {w, n->panel->size[1]}}});
            fit_requests.insert(d.node); // the text reflows: the height follows
            fit_width[d.node] = w;
        }
    } else if (d.kind == Drag::Kind::Resize) {
        const NodeView *n = ed_->session().snapshot.node(d.node);
        drag = d; // `resized_size` reads the drag that has just ended
        const Vec2 size = resized_size(nullptr);
        drag = {};
        move_snap_ = {};
        const float w = size.x, h = size.y;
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
    const NodeView *n = ed_->session().snapshot.node(*id);
    if (!n || !n->widget)
        return;
    if (const auto v = typed_value(*n->widget, text))
        ed_->session().widget_input(*id, *v);
}

bool PanelCanvas::put_on_panel(NodeId id)
{
    if (!ed_->session().can_edit() || !ed_->session().snapshot.scope.empty())
        return false;
    const NodeView *n = ed_->session().snapshot.node(id);
    if (!n || !n->widget || n->panel)
        return false;
    const Vec2 size = is_note(*n) ? Vec2{note_width, note_line_height} : widget_size(*n);
    ed_->session().place_on_panel(id, {size.x, size.y});
    if (is_note(*n))
        fit_requests.insert(id); // its height follows its text
    return true;
}

bool PanelCanvas::remove_from_panel(NodeId id)
{
    if (!ed_->session().can_edit())
        return false;
    ed_->session().req(protocol::req::SetPanel{id, std::nullopt});
    return true;
}

// ----------------------------------------------------------------- alignment

std::vector<const NodeView *> PanelCanvas::selected_nodes() const
{
    std::vector<const NodeView *> out;
    for (const NodeView *n : panel_nodes())
        if (ed_->selection.contains(n->id))
            out.push_back(n);
    return out;
}

std::vector<Rect> PanelCanvas::selected_rects() const
{
    std::vector<Rect> out;
    for (const NodeView *n : selected_nodes())
        out.push_back({n->panel->pos[0], n->panel->pos[1], n->panel->size[0], n->panel->size[1]});
    return out;
}

std::vector<Rect> PanelCanvas::other_rects() const
{
    std::vector<Rect> out;
    for (const NodeView *n : panel_nodes())
        if (!ed_->selection.contains(n->id))
            out.push_back(
                {n->panel->pos[0], n->panel->pos[1], n->panel->size[0], n->panel->size[1]});
    return out;
}

namespace {
/// The new places of `nodes` in one request (one step of undo); the objects that stay are not sent.
bool send_places(client::Session &s, const std::vector<const NodeView *> &nodes,
                 const std::vector<Rect> &after)
{
    std::vector<std::pair<NodeId, std::optional<PanelPlacement>>> items;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const std::array<float, 2> to{std::round(after[i].x), std::round(after[i].y)};
        if (to != nodes[i]->panel->pos)
            items.emplace_back(nodes[i]->id, PanelPlacement{to, nodes[i]->panel->size});
    }
    const bool any = !items.empty();
    s.set_panels(std::move(items));
    return any;
}
} // namespace

bool PanelCanvas::align_selection(Align how)
{
    if (!arrange || !ed_->session().can_edit())
        return false;
    const auto nodes = selected_nodes();
    if (nodes.size() < 2)
        return false;
    return send_places(ed_->session(), nodes, align_rects(selected_rects(), how));
}

bool PanelCanvas::distribute_selection(Distribute how)
{
    if (!arrange || !ed_->session().can_edit())
        return false;
    const auto nodes = selected_nodes();
    if (nodes.size() < 3)
        return false;
    return send_places(ed_->session(), nodes, distribute_rects(selected_rects(), how));
}

// ----------------------------------------------------------------- notes

Rect PanelCanvas::note_marker(const NodeView &n, bool left) const
{
    const Rect r = rect_of(n);
    const float s = 8; // a marker is 8 x 8 px at the middle of a side
    return {(left ? r.x : r.right()) - s / 2, r.y + r.h / 2 - s / 2, s, s};
}

void PanelCanvas::poll()
{
    if (const auto id = std::exchange(ed_->session().new_note, std::nullopt)) {
        selected = *id;
        ed_->selection = {*id};
        note_edit = *id; // the user wanted to write: the editor opens over it
    }
}

Vec2 PanelCanvas::note_place_in_patch() const
{
    // where the patch view shows it when the user goes back there: near the top left corner of
    // what it shows now (a note lies under the other objects, so it may cover some of them)
    const Vec2 p = ed_->view.to_patch({60, 60});
    return {std::round(p.x / 10) * 10, std::round(p.y / 10) * 10};
}

bool PanelCanvas::new_note_at(Vec2 screen)
{
    if (!arrange || !ed_->session().can_edit() || !ed_->session().snapshot.scope.empty())
        return false;
    // the grid of Arrange: a point of the sheet, a multiple of the step
    const Vec2 p = to_panel(screen);
    const float x = std::max(0.0f, std::round(p.x / panel_grid) * panel_grid);
    const float y = std::max(0.0f, std::round(p.y / panel_grid) * panel_grid);
    const Vec2 at = note_place_in_patch();
    client::Pending pending{
        client::Pending::Kind::NoteOnPanel, {note_width, note_line_height}, {x, y}};
    ed_->session().request(protocol::req::CreateNode{"note", {at.x, at.y}}, pending);
    fit_requests.clear(); // the new note is measured when the user is done writing
    return true;
}

bool PanelCanvas::new_note_free()
{
    if (!ed_->session().can_edit() || !ed_->session().snapshot.scope.empty())
        return false;
    const PanelPlacement spot = ed_->session().next_free_spot({note_width, note_line_height});
    const Vec2 at = note_place_in_patch();
    client::Pending pending{
        client::Pending::Kind::NoteOnPanel, {note_width, note_line_height}, spot.pos};
    ed_->session().request(protocol::req::CreateNode{"note", {at.x, at.y}}, pending);
    return true;
}

void PanelCanvas::commit_note_edit(const std::string &markdown, float height)
{
    const auto id = std::exchange(note_edit, std::nullopt);
    if (!id || !ed_->session().can_edit())
        return;
    ed_->session().req(protocol::req::SetAttr{*id, "text", Value::string(markdown)});
    const NodeView *n = ed_->session().snapshot.node(*id);
    if (height > 0 && n && n->panel)
        ed_->session().req(protocol::req::SetPanel{
            *id,
            PanelPlacement{n->panel->pos, {n->panel->size[0], std::max(height, min_widget_side)}}});
}

bool PanelCanvas::set_note_tone(NodeId id, const std::string &tone)
{
    if (!ed_->session().can_edit() || (tone != "text" && tone != "weak" && tone != "dim"))
        return false;
    ed_->session().req(protocol::req::SetAttr{id, "tone", Value::symbol(tone)});
    return true;
}

bool PanelCanvas::set_note_size(NodeId id, int size)
{
    const NodeView *n = ed_->session().snapshot.node(id);
    if (!n || !is_note(*n) || !ed_->session().can_edit())
        return false;
    const std::string md = note_with_heading(note_markdown(*n), note_level_of_size(size));
    ed_->session().req(protocol::req::SetAttr{id, "text", Value::string(md)});
    fit_requests.insert(id);
    fit_text[id] = md; // measured once the engine has the new text
    return true;
}

bool PanelCanvas::delete_node(NodeId id)
{
    if (!ed_->session().can_edit())
        return false;
    ed_->selection = {id};
    if (selected == id)
        selected.reset();
    return ed_->delete_selection();
}

} // namespace hy::editor
