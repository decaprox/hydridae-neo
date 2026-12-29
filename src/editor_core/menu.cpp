#include "hy/editor_core/menu.hpp"

#include <cctype>

namespace hy::editor {

namespace {

MenuItem item(std::string id, std::string label, std::string shortcut, bool enabled)
{
    MenuItem m;
    m.id = std::move(id);
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.enabled = enabled;
    return m;
}
MenuItem check(std::string id, std::string label, std::string shortcut, bool on)
{
    MenuItem m = item(std::move(id), std::move(label), std::move(shortcut), true);
    m.checkable = true;
    m.checked = on;
    return m;
}
MenuItem sep()
{
    MenuItem m;
    m.separator = true;
    return m;
}

} // namespace

std::vector<MenuItem> menu_items(Menu menu, const MenuState &s)
{
    const bool edit = s.can_edit;
    const bool free = edit && !s.locked;
    const bool selected = s.selected > 0;
    switch (menu) {
    case Menu::File:
        return {item("file.new", "New", "Ctrl+N", edit),
                item("file.open", "Open…", "Ctrl+O", edit),
                item("file.open_reference", "Open for reference…", "Ctrl+Shift+O", true),
                item("file.save", "Save", "Ctrl+S", edit),
                item("file.save_as", "Save as…", "Ctrl+Shift+S", edit),
                sep(),
                item("file.quit", "Quit", "", true)};
    case Menu::Edit:
        return {item("edit.undo", "Undo", "Ctrl+Z", edit && s.can_undo),
                item("edit.redo", "Redo", "Ctrl+Shift+Z", edit && s.can_redo),
                sep(),
                item("edit.cut", "Cut", "Ctrl+X", free && selected),
                item("edit.copy", "Copy", "Ctrl+C", !s.locked && selected),
                item("edit.paste", "Paste", "Ctrl+V", free),
                item("edit.duplicate", "Duplicate", "Ctrl+D", free && selected),
                item("edit.delete", "Delete", "Del", free && (selected || s.connection_selected)),
                sep(),
                item("edit.select_all", "Select all", "Ctrl+A", !s.locked),
                item("edit.edit_text", "Edit text", "Enter", free && s.selected == 1),
                sep(),
                item("edit.encapsulate", "Encapsulate selection", "Ctrl+G", free && selected),
                item("edit.open_sub", "Open subpatch", "Ctrl+Down", edit && s.selected_is_subpatch),
                item("edit.close_sub", "Close subpatch", "Ctrl+Up", edit && s.in_subpatch)};
    case Menu::View:
        return {check("view.run_mode", "Lock", s.lock_key, s.locked),
                item("view.lock_key", "Lock key…", "", true),
                item("view.reset_zoom", "Reset zoom", "", true),
                item("view.reset_layout", "Reset layout", "", true),
                check("view.snap", "Snap to guides", "", s.snap_on),
                sep(),
                check("view.detach_panel", "Detach panel", "F2", s.panel_detached),
                check("view.devices", "Devices window", "", s.devices_open),
                check("view.palette", "Palette", "", s.palette_open),
                check("view.inspector", "Inspector", "", s.inspector_open),
                check("view.log", "Log", "", s.log_shown),
                check("view.log_window", "Log window", "", s.log_window_open)};
    case Menu::Help:
        return {item("help.node", "Help for the selected node", "F1", s.selected == 1),
                item("help.guide", "User guide", "", true), sep(),
                item("help.shortcuts", "Keyboard shortcuts", "", true),
                item("help.about", "About", "", true)};
    case Menu::Top: // the ids are the old ones of the File menu
        return {item("file.copy_files", "Copy files…", "", edit),
                item("file.settings", "Settings…", "Ctrl+,", true),
                item("file.disconnect", "Disconnect", "", true)};
    }
    return {};
}

std::string command_name(std::string_view id)
{
    if (id == "view.run_mode") // the menu says Lock
        return "lock";
    std::string_view rest = id;
    for (const std::string_view menu : {"file.", "edit.", "view.", "help."})
        if (rest.starts_with(menu)) {
            rest.remove_prefix(menu.size());
            break;
        }
    std::string out;
    for (const char c : rest)
        out += c == '.' || c == '_' || c == ' '
                   ? '-'
                   : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::pair<std::string, std::string>> shortcut_list(std::string_view lock_key)
{
    return {{"Ctrl+O", "Open"},
            {"Ctrl+Shift+O", "Open a patch for reference (read-only, to copy from)"},
            {"Ctrl+S", "Save"},
            {"Ctrl+Shift+S", "Save as"},
            {"Ctrl+Z", "Undo"},
            {"Ctrl+Shift+Z", "Redo"},
            {"Ctrl+X / Ctrl+C / Ctrl+V", "Cut / Copy / Paste"},
            {"Ctrl+D", "Duplicate"},
            {"Del", "Delete"},
            {"Ctrl+A", "Select all"},
            {"N", "New object"},
            {"M", "New message box (type its content)"},
            {"B / T / C", "New bang / toggle / note under the mouse"},
            {"I / F / S / D / L", "New integer box / float box / slider / dial / LED"},
            {"Enter", "Edit text"},
            {"Ctrl+G", "Encapsulate selection"},
            {"Ctrl+Down / Ctrl+Up", "Open / close subpatch"},
            {std::string(lock_key),
             "Lock / unlock the patch, or the panel (arrange); View → Lock key…"},
            {"Ctrl+F", "Search the palette"},
            {"F1", "Help for the selected node: an example to look at and copy from"},
            {"?", "Keyboard shortcuts (this list)"},
            {"Alt+X", "Command line: any menu command by name (Esc or Ctrl+G closes)"},
            {"Ctrl+Tab", "Switch between the patch and the panel"},
            {"Ctrl+1 … 9", "Recall preset 1 … 9"},
            {"Ctrl+Shift+1 … 9", "Store the values now into preset 1 … 9"},
            {"F2", "Detach the panel into a window / attach it back"},
            {"F11", "Present: only the panel, full screen (panel mode)"},
            {"Esc", "Leave Present; finish writing a note; from the palette or the inspector back "
                    "to the canvas"},
            {"wheel", "Pan"},
            {"Shift+wheel", "Pan sideways"},
            {"Ctrl+wheel", "Zoom"},
            {"middle / right drag", "Pan"},
            {"double click", "New object / edit text"},
            {"wheel (panel)", "Zoom the sheet around the pointer"},
            {"Shift+click (panel)", "Add a widget to the selection / take it out"},
            {"drag (panel, arrange)", "Select the widgets a frame touches; Shift adds"},
            {"double click (panel, arrange)", "New note on the sheet / write a note"}};
}

} // namespace hy::editor
