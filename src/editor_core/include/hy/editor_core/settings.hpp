// The editor's settings file (06-editor §3): JSON in `$XDG_CONFIG_HOME/hydridae/editor.json`, the
// same file and keys as the Rust editor. Qt-free.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hy::editor {

struct Settings
{
    std::string addr = "127.0.0.1:7477";
    std::string name; // empty: $USER, else "editor"
    bool want_edit = true;
    std::vector<std::string> recent;
    std::string theme = "Dark"; // "Dark" | "Light" | "System"
    double scale = 1.0;         // 0.75 … 2.0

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
