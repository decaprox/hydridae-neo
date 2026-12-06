// The engine's own settings file (X-35): `$XDG_CONFIG_HOME/hydridae/hyd.json` (`$HYD_SETTINGS`
// names another), read when `hyd` starts and written when an editor changes them. A flag or a
// variable given to `hyd` wins over what the file says.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hy::hyd {

struct EngineFile
{
    std::string python_venv;             // "": none
    std::uint32_t python_timeout_ms = 0; // 0: never
    std::string lsp_command;             // "": the usual servers
    std::vector<std::string> lib_dirs;   // more library folders (after --lib, HYDRIDAE_LIB_PATH)
    friend bool operator==(const EngineFile &, const EngineFile &) = default;
};

/// `$HYD_SETTINGS`, else `$XDG_CONFIG_HOME/hydridae/hyd.json` (`~/.config` when the variable is
/// empty or relative).
std::filesystem::path engine_file_path();
/// A missing, unreadable or broken file gives the defaults.
EngineFile load_engine_file(const std::filesystem::path &path);
/// Pretty JSON; false on failure.
bool save_engine_file(const std::filesystem::path &path, const EngineFile &f);

} // namespace hy::hyd
