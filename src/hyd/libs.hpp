// The registry of `hyd`: standard nodes, abstractions and libraries (hyd/libs.rs).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "hy/engine/library.hpp"
#if __has_include("hy/python/libs.hpp")
#include "hy/python/libs.hpp"
#define HYD_WITH_PYTHON 1
#endif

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
#ifdef HYD_WITH_PYTHON
    python::Libraries py_libs; // `.py` node libraries (07 §1.3)
#endif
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
