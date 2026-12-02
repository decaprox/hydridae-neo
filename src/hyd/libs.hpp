// The registry of `hyd`: standard nodes, abstractions and libraries (hyd/libs.rs).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "hy/engine/library.hpp"

namespace hy::hyd {

/// The search path: the given directories (default `./libs` if it exists), then the ones in
/// HYDRIDAE_LIB_PATH (separated like PATH).
std::vector<std::filesystem::path> lib_dirs(const std::vector<std::filesystem::path> &given);

/// A plugin that build_registry loaded (07 §2).
struct PluginRecord
{
    std::filesystem::path path;
    std::string name, version;
    std::vector<std::string> types;
};

struct Loaded
{
    Registry registry;
    Libraries abstractions;
    std::vector<std::string> problems;
    std::vector<PluginRecord> plugins;
};

/// The plugins to load: the `--plugin` flags, or else HYDRIDAE_PLUGINS (separated by `:`).
std::vector<std::filesystem::path> plugin_paths(const std::vector<std::filesystem::path> &given);

/// Builds the registry: standard nodes, plugins, abstractions. Problems are to be printed as
/// `warning: …`. Without plugin support, plugins are a problem ("ignored").
Loaded build_registry(const std::vector<std::filesystem::path> &dirs,
                      const std::vector<std::filesystem::path> &plugins = {});

} // namespace hy::hyd
