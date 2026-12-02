// The editor's settings file (06-editor §3): JSON in `$XDG_CONFIG_HOME/hydridae/editor.json`, the
// same file and keys as the Rust editor. Qt-free.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace hy::editor {

/// Where a floating window of the main window is and how (M12-03): its rectangle in pixels of the
/// main window, whether it is open, folded to its title, and kept over the other windows.
struct WindowLayout
{
    bool placed = false; // the user moved or resized it: `x`, `y`, `w`, `h` mean something
    int x = 0, y = 0, w = 0, h = 0;
    bool visible = true;
    bool collapsed = false;
    bool pinned = false;
    friend bool operator==(const WindowLayout &, const WindowLayout &) = default;
};

struct Settings
{
    std::string addr = "127.0.0.1:7477";
    std::string name; // empty: $USER, else "editor"
    bool want_edit = true;
    std::vector<std::string> recent;
    std::string theme = "Dark"; // "Dark" | "Light" | "System"
    double scale = 1.0;         // 0.75 … 2.0
    /// Floating windows by id ("palette", "inspector", "log"…). A new optional key, written last
    /// and only when not empty; the Rust editor ignores it.
    std::map<std::string, WindowLayout> layout;

    /// `$XDG_CONFIG_HOME/hydridae/editor.json`; `~/.config` when the variable is empty or relative.
    static std::filesystem::path default_path();
    /// An unreadable or broken file gives the defaults, silently.
    static Settings load(const std::filesystem::path &path);
    /// Writes pretty JSON with the keys in the documented order; false on failure.
    bool save(const std::filesystem::path &path) const;
    /// The name to show to the engine: `name`, else $USER, else "editor".
    std::string client_name() const;
    /// Puts an address first in `recent` (no duplicates, at most 8).
    void remember(const std::string &address);
};

} // namespace hy::editor
