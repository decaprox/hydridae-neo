// Paths and environment: the minimum hy::core and the CLI need (02-core, 03-engine §CLI).
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hy::sys {

/// Value of an environment variable; nullopt when unset.
std::optional<std::string> getenv_string(const char *name);

/// `$HOME`, nullopt when unset or empty.
std::optional<std::filesystem::path> home_dir();

/// `$XDG_CONFIG_HOME/hydridae`; when the variable is empty or relative, `~/.config/hydridae`
/// (06-editor §settings). Empty path when there is no home directory either.
std::filesystem::path config_dir();

/// Splits a `:`-separated path list (HYDRIDAE_LIB_PATH, HYDRIDAE_PLUGINS); empty items are dropped.
std::vector<std::filesystem::path> split_path_list(std::string_view list);

} // namespace hy::sys
