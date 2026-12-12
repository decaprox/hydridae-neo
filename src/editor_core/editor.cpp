#include "hy/editor_core/editor.hpp"

#include <algorithm>

namespace hy::editor {

using namespace protocol;

std::vector<NodeId> Editor::selected_ids() const
{
    return {selection.begin(), selection.end()};
}

void Editor::sync()
{
    std::erase_if(selection, [this](NodeId id) { return s_->snapshot.node(id) == nullptr; });
    if (selected_connection) {
        const auto has = [&](const Connection &c) {
            return c.from == selected_connection->first && c.to == selected_connection->second;
        };
        if (!std::ranges::any_of(s_->snapshot.connections, has))
            selected_connection.reset();
    }
    std::erase_if(bends, [this](const auto &b) {
        const auto has = [&](const Connection &c) {
            return c.from == b.first.first && c.to == b.first.second;
        };
        return !std::ranges::any_of(s_->snapshot.connections, has);
    });
    // moves the engine has done (or a node that went away) need no memory any more
    std::erase_if(moved_, [this](const auto &kv) {
        const NodeView *n = s_->snapshot.node(kv.first);
        return !n || n->pos == kv.second;
    });
    if (s_->select) {
        selection.clear();
        for (const NodeId id : *s_->select)
            selection.insert(id);
        selected_connection.reset();
        s_->select.reset();
    }
}

MenuState Editor::menu_state() const
{
    MenuState m;
    m.can_edit = s_->can_edit();
    m.locked = run_mode;
    m.can_undo = s_->snapshot.doc.can_undo;
    m.can_redo = s_->snapshot.doc.can_redo;
    m.selected = selection.size();
    m.connection_selected = selected_connection.has_value();
    if (selection.size() == 1)
        if (const NodeView *n = s_->snapshot.node(*selection.begin()))
            m.selected_is_subpatch = n->ty == "p";
    m.in_subpatch = !s_->snapshot.scope.empty();
    return m;
}

// ---------------------------------------------------------------- selection

void Editor::select_only(NodeId id)
{
    selection = {id};
    selected_connection.reset();
}

void Editor::toggle_selected(NodeId id)
{
    if (!selection.erase(id))
        selection.insert(id);
    selected_connection.reset();
}

void Editor::clear_selection()
{
    selection.clear();
    selected_connection.reset();
}

void Editor::select_all()
{
    if (locked())
        return;
    selected_connection.reset();
    for (const NodeView &n : nodes())
        selection.insert(n.id);
}

void Editor::select_in_rect(const Rect &r, bool add)
{
    if (!add)
        selection.clear();
    selected_connection.reset();
    for (const NodeView &n : nodes()) {
        const Rect b = node_rect(n, view);
        const bool touches =
            b.x <= r.right() && b.right() >= r.x && b.y <= r.bottom() && b.bottom() >= r.y;
        if (touches)
            selection.insert(n.id);
    }
}

void Editor::select_connection(PortRef from, PortRef to)
{
    selection.clear();
    selected_connection = std::pair{from, to};
}

// ---------------------------------------------------------------- commands

std::optional<Vec2> Editor::autopatch_place() const
{
    if (!free() || selection.size() != 1)
        return std::nullopt;
    const NodeView *n = s_->snapshot.node(*selection.begin());
    if (!n || n->ports.outlets.empty())
        return std::nullopt;
    View unit;
    unit.offset = {0, 0};
    unit.zoom = 1;
    const Rect r = node_rect(*n, unit);
    return Vec2{n->pos[0], std::round(n->pos[1] + r.h + 20)};
}

bool Editor::insert_object(const std::string &text, Vec2 patch_pos,
                           std::pair<PortRef, PortRef> wire)
{
    if (!free())
        return false;
    client::Pending pending{client::Pending::Kind::Select};
    pending.connect_from = wire.first;
    pending.connect_to = wire.second;
    pending.unwire = wire;
    s_->request(req::CreateNode{text, {std::round(patch_pos.x), std::round(patch_pos.y)}}, pending);
    return true;
}

bool Editor::add_object(const std::string &text, Vec2 patch_pos, bool autopatch)
{
    if (!free())
        return false;
    client::Pending pending{client::Pending::Kind::Select};
    if (const auto below = autopatch
                               ? autopatch_place()
                               : std::nullopt) { // autopatch: under the selected one, connected
        patch_pos = *below;
        pending.connect_from = PortRef{*selection.begin(), 0};
    }
    s_->request(req::CreateNode{text, {patch_pos.x, patch_pos.y}}, pending);
    return true;
}

bool Editor::add_from_palette(const std::string &text, Vec2 view_size, std::optional<Vec2> at)
{
    if (!free())
        return false;
    // a click in the palette: autopatch with a selected node, as a key on the canvas does
    if (at) {
        const Vec2 q = view.to_patch(*at);
        return add_object(text, {std::round(q.x), std::round(q.y)}, true);
    }
    const Shift sh = add_shift(added_++);
    const Vec2 p = view.to_patch({0.4f * view_size.x, 0.35f * view_size.y});
    return add_object(text, {std::round(p.x + sh.dx), std::round(p.y + sh.dy)}, true);
}

bool Editor::set_text(NodeId id, const std::string &text)
{
    if (!free())
        return false;
    s_->req(req::SetText{id, text});
    return true;
}

bool Editor::delete_selection()
{
    if (!free())
        return false;
    if (selected_connection) {
        s_->req(req::Disconnect{selected_connection->first, selected_connection->second});
        selected_connection.reset();
        return true;
    }
    if (selection.empty())
        return false;
    s_->req(req::DeleteNodes{selected_ids()});
    selection.clear();
    return true;
}

bool Editor::move_selection(Vec2 d)
{
    if (!free() || selection.empty())
        return false;
    req::MoveNodes m;
    for (const NodeId id : selection)
        if (const NodeView *n = s_->snapshot.node(id)) {
            const auto it = moved_.find(id);
            const std::array<float, 2> from = it != moved_.end() ? it->second : n->pos;
            const std::array<float, 2> to{std::round(from[0] + d.x), std::round(from[1] + d.y)};
            m.moves.emplace_back(id, to);
            moved_.insert_or_assign(id, to);
        }
    s_->req(std::move(m));
    return true;
}

std::vector<Rect> Editor::selected_rects() const
{
    std::vector<Rect> out;
    const View patch_units{{0, 0}, 1}; // no offset, no zoom: the rectangles are in patch units
    for (const NodeView &n : s_->snapshot.nodes)
        if (selection.contains(n.id))
            out.push_back(node_rect(n, patch_units));
    return out;
}

std::vector<Rect> Editor::other_rects() const
{
    std::vector<Rect> out;
    const View patch_units{{0, 0}, 1};
    for (const NodeView &n : s_->snapshot.nodes)
        if (!selection.contains(n.id))
            out.push_back(node_rect(n, patch_units));
    return out;
}

namespace {
/// The nodes of the selection in the order `selected_rects` lists them.
std::vector<const NodeView *> selected_nodes(const client::Session &s, const std::set<NodeId> &sel)
{
    std::vector<const NodeView *> out;
    for (const NodeView &n : s.snapshot.nodes)
        if (sel.contains(n.id))
            out.push_back(&n);
    return out;
}
} // namespace

bool Editor::align_selection(Align how)
{
    if (!free() || selection.size() < 2)
        return false;
    const auto nodes = selected_nodes(*s_, selection);
    const auto before = selected_rects();
    const auto after = align_rects(before, how);
    req::MoveNodes m;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const std::array<float, 2> to{std::round(after[i].x), std::round(after[i].y)};
        if (to != nodes[i]->pos)
            m.moves.emplace_back(nodes[i]->id, to);
    }
    if (m.moves.empty())
        return false;
    s_->req(std::move(m)); // one request: one step of undo
    return true;
}

bool Editor::distribute_selection(Distribute how)
{
    if (!free() || selection.size() < 3)
        return false;
    const auto nodes = selected_nodes(*s_, selection);
    const auto after = distribute_rects(selected_rects(), how);
    req::MoveNodes m;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const std::array<float, 2> to{std::round(after[i].x), std::round(after[i].y)};
        if (to != nodes[i]->pos)
            m.moves.emplace_back(nodes[i]->id, to);
    }
    if (m.moves.empty())
        return false;
    s_->req(std::move(m));
    return true;
}

bool Editor::connect(PortRef from, PortRef to)
{
    if (!free())
        return false;
    s_->req(req::Connect{from, to});
    return true;
}

bool Editor::disconnect(PortRef from, PortRef to)
{
    if (!free())
        return false;
    s_->req(req::Disconnect{from, to});
    return true;
}

bool Editor::undo()
{
    if (!s_->can_edit() || !s_->snapshot.doc.can_undo)
        return false;
    s_->req(req::Undo{});
    return true;
}

bool Editor::redo()
{
    if (!s_->can_edit() || !s_->snapshot.doc.can_redo)
        return false;
    s_->req(req::Redo{});
    return true;
}

bool Editor::copy()
{
    if (locked() || selection.empty())
        return false;
    s_->request(req::Copy{selected_ids()}, client::Pending{client::Pending::Kind::Clipboard});
    return true;
}

bool Editor::cut()
{
    if (!free() || selection.empty())
        return false;
    copy();
    return delete_selection();
}

bool Editor::paste()
{
    if (!free())
        return false;
    std::optional<std::string> text = clipboard_text ? clipboard_text() : std::nullopt;
    if (!text)
        text = s_->clipboard;
    if (!text)
        return false;
    s_->request(req::Paste{std::move(*text), {20.0f, 20.0f}},
                client::Pending{client::Pending::Kind::Select});
    return true;
}

bool Editor::duplicate()
{
    if (!free() || selection.empty())
        return false;
    s_->request(req::Copy{selected_ids()}, client::Pending{client::Pending::Kind::Duplicate});
    return true;
}

bool Editor::encapsulate_selection()
{
    if (!free() || selection.empty())
        return false;
    s_->request(req::Encapsulate{selected_ids()}, client::Pending{client::Pending::Kind::Select});
    return true;
}

bool Editor::open_subpatch()
{
    if (!s_->can_edit() || selection.size() != 1)
        return false;
    const NodeView *n = s_->snapshot.node(*selection.begin());
    if (!n || n->ty != "p")
        return false;
    s_->req(req::EnterSub{n->id});
    clear_selection();
    return true;
}

bool Editor::close_subpatch()
{
    if (!s_->can_edit() || s_->snapshot.scope.empty())
        return false;
    const NodeId from = s_->snapshot.scope.back().node;
    s_->req(req::ExitSub{});
    // the subpatch we left is the natural selection of the level above
    s_->select = std::vector<NodeId>{from};
    clear_selection();
    return true;
}

bool Editor::save()
{
    if (!s_->can_edit())
        return false;
    s_->req(req::Save{std::nullopt});
    return true;
}

bool Editor::toggle_run_mode()
{
    run_mode = !run_mode;
    if (run_mode)
        clear_selection();
    return run_mode;
}

void Editor::focus_node(NodeId id, Vec2 view_size)
{
    const NodeView *n = s_->snapshot.node(id);
    if (!n)
        return;
    const Rect r = node_rect(*n, view);
    view.offset.x += view_size.x / 2 - (r.x + r.w / 2);
    view.offset.y += view_size.y / 2 - (r.y + r.h / 2);
    select_only(id);
}

void Editor::reset_zoom()
{
    view.zoom_at({0, 0}, 1.0f / view.zoom);
}

} // namespace hy::editor
