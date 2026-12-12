// The editor controller (06-editor §1.1): the one place where the state of the editor changes.
// Views and menu actions call these methods; the tests call them directly. It owns the
// selection, the view and the run mode; everything that changes the document goes to the engine
// through the client Session (the editor does not execute nodes or keep their state).
#pragma once

#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>

#include "hy/client/session.hpp"
#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/layout_tools.hpp"
#include "hy/editor_core/menu.hpp"
#include "hy/editor_core/palette.hpp"

namespace hy::editor {

class Editor
{
public:
    explicit Editor(client::Session &session)
        : s_(&session)
    {}

    client::Session &session() noexcept { return *s_; }
    const client::Session &session() const noexcept { return *s_; }

    View view;
    /// Run mode (Ctrl+E): the canvas is locked, widgets are operated.
    bool run_mode = false;
    std::set<NodeId> selection;
    std::optional<std::pair<PortRef, PortRef>> selected_connection;
    /// The form of a connection edited by hand (X-20): where its horizontal run lies between the
    /// two ends, 0..1. Local to this editor (the patch file has no place for it).
    std::map<std::pair<PortRef, PortRef>, float> bends;
    /// What Paste pastes: the system clipboard, as the UI reads it (a fragment copied in another
    /// window or editor). Unset or nullopt: the last fragment this session copied.
    std::function<std::optional<std::string>()> clipboard_text;

    // ------------------------------------------------------------ state
    /// To call after the session was polled: forgets what no longer exists and takes what the
    /// engine asked to select (after a create or a paste).
    void sync();
    const std::vector<protocol::NodeView> &nodes() const noexcept { return s_->snapshot.nodes; }
    bool locked() const noexcept { return run_mode; }
    /// Editing is possible: we hold the lock and are not in run mode.
    bool free() const noexcept { return s_->can_edit() && !run_mode; }
    MenuState menu_state() const;

    // ------------------------------------------------------------ selection
    void select_only(NodeId id);
    void toggle_selected(NodeId id);
    void clear_selection();
    void select_all();
    /// Selects the nodes whose boxes touch the screen rectangle (rubber band).
    void select_in_rect(const Rect &screen, bool add = false);
    void select_connection(PortRef from, PortRef to);

    // ------------------------------------------------------------ commands (false: not allowed)
    /// A new object with the given box text at a patch position.
    /// Autopatch (as in Pd): with exactly one node selected that has an outlet, a new object goes
    /// under it (this place, patch units) and its first outlet is connected to the new one's first
    /// inlet; nullopt otherwise.
    std::optional<Vec2> autopatch_place() const;
    /// `autopatch`: with one node selected that has an outlet, the new one goes under it and is
    /// connected (see `autopatch_place`); otherwise, and without it, it goes to `patch_pos`.
    /// A new object put into a connection: wired from its outlet to the new inlet 0, from the new
    /// outlet 0 to its inlet; the connection goes.
    bool insert_object(const std::string &text, Vec2 patch_pos, std::pair<PortRef, PortRef> wire);
    bool add_object(const std::string &text, Vec2 patch_pos, bool autopatch = false);
    /// A click in the palette: the middle of the visible area, shifted by the number added so far.
    /// `at`: the screen position of the mouse when it is over the canvas; the object goes right
    /// under it. Otherwise the middle-ish of the visible area, shifted.
    bool add_from_palette(const std::string &text, Vec2 view_size,
                          std::optional<Vec2> at = std::nullopt);
    bool set_text(NodeId id, const std::string &text);
    bool delete_selection();
    bool move_selection(Vec2 patch_delta);
    /// Aligns the selected nodes (two or more) to the group, or spreads three or more evenly:
    /// one `MoveNodes`, so one step of undo (M12-06). The rectangles are the nodes' own, in patch
    /// units.
    bool align_selection(Align how);
    bool distribute_selection(Distribute how);
    /// The rectangles of the selected nodes in patch units, and of all the others.
    std::vector<Rect> selected_rects() const;
    std::vector<Rect> other_rects() const;
    bool connect(PortRef from, PortRef to);
    bool disconnect(PortRef from, PortRef to);
    bool undo();
    bool redo();
    bool copy();
    bool cut();
    bool paste();
    bool duplicate();
    bool encapsulate_selection();
    bool open_subpatch();
    bool close_subpatch();
    bool save();
    bool toggle_run_mode();
    /// Puts the node at the middle of a view of `view_size` and selects it.
    void focus_node(NodeId id, Vec2 view_size);
    void reset_zoom();

private:
    // the positions asked for by moves not yet in the snapshot: quick moves (arrow keys) build on
    // them, not on what the engine has sent so far
    std::map<NodeId, std::array<float, 2>> moved_;
    std::vector<NodeId> selected_ids() const;

    client::Session *s_;
    std::size_t added_ = 0;
};

} // namespace hy::editor
