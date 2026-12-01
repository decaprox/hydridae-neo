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

struct Loaded
{
    Registry registry;
    Libraries abstractions;
    std::vector<std::string> problems;
};

/// Builds the registry. Problems are to be printed as `warning: …`.
Loaded build_registry(const std::vector<std::filesystem::path> &dirs);

} // namespace hy::hyd
