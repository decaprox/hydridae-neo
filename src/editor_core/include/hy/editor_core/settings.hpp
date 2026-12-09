// The editor's settings file (06-editor §3): JSON in `$XDG_CONFIG_HOME/hydridae/editor.json`, the
// same file and keys as the Rust editor. Qt-free.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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

inline constexpr std::string_view default_lock_key = "Ctrl+E";

struct Settings
{
    std::string addr = "127.0.0.1:7477";
    std::string name; // empty: $USER, else "editor"
    bool want_edit = true;
    std::vector<std::string> recent;
    std::string theme = "Dark"; // "Dark" | "Light" | "System"
    double scale = 1.0;         // 0.75 … 2.0
    /// The key that locks and unlocks the patch (run mode) and the panel (Arrange), in Qt's
    /// portable text (`Ctrl+E`, `F4`, `Ctrl+Shift+L`). A new optional key, written only when it is
    /// not the default; the Rust editor ignores it.
    std::string lock_key = std::string(default_lock_key);
    /// Floating windows by id ("palette", "inspector", "log"…). A new optional key, written last
    /// and only when not empty; the Rust editor ignores it.
    std::map<std::string, WindowLayout> layout;
    /// The folders bookmarked in the file dialog (paths under the engine's root). A new optional
    /// key, written last and only when not empty.
    std::vector<std::string> bookmarks;
    /// The folders patches were last opened from or saved to (newest first, at most 8). A new
    /// optional key, written last and only when not empty.
    std::vector<std::string> recent_dirs;
    /// The same on this computer (the file dialog's This computer tab), absolute. A new optional
    /// key, written last and only when not empty.
    std::vector<std::string> recent_local_dirs;
    /// The main window: where and how big, maximized (Qt's saved geometry, base64). A new
    /// optional key, written last and only when not empty.
    std::string window;
    /// For a slow link (X-41): frames compressed, and at most this many updates of values and
    /// widgets per second (0: as the engine sends them). New optional keys, written last and only
    /// when set.
    bool compress = false;
    double max_rate_hz = 0;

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
