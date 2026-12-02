// What the menus offer and when (06-editor §12): the single place that decides "enabled" and
// "checked". The views map the items to QActions.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace hy::editor {

struct MenuState
{
    bool can_edit = false; // the client holds the edit lock
    bool locked = false;   // run mode (Ctrl+E): the canvas is locked
    bool can_undo = false;
    bool can_redo = false;
    std::size_t selected = 0; // selected nodes
    bool connection_selected = false;
    bool selected_is_subpatch = false; // exactly one selected node, a `p`
    bool in_subpatch = false;          // a subpatch is open
    bool panel_detached = false;       // the panel is in a window of its own (View → Detach panel)
    bool devices_open = false;
    bool palette_open = true;   // the floating window Palette (View → Palette)
    bool inspector_open = true; // the floating window Inspector (View → Inspector)
    bool snap_on = true;   // dragged objects snap to guides and equal gaps (View → Snap to guides)
    bool log_shown = true; // the log watermark in the corner (View → Log)
    bool log_window_open = false; // the full log in its own window (View → Log window)
};

struct MenuItem
{
    std::string id; // stable name, e.g. "edit.undo"; empty for a separator
    std::string label;
    std::string shortcut;
    bool enabled = true;
    bool checked = false;
    bool checkable = false;
    bool separator = false;
};

enum class Menu { File, Edit, View, Help };

std::vector<MenuItem> menu_items(Menu menu, const MenuState &s);

/// `ctrl_` shortcuts of the three groups for the "Keyboard shortcuts" window.
std::vector<std::pair<std::string, std::string>> shortcut_list();

} // namespace hy::editor
