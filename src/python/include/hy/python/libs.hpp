// Node libraries in Python (07 §1.3): `.py` files in the library directories and one level of
// subdirectories (files starting with `_` are skipped); module `hylib_<stem>`, node types
// `<stem>.<name>`; reloaded when a file changes.
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "hy/engine/engine.hpp"

namespace hy::python {

class Libraries
{
public:
    /// Loads every library file into `registry`. Problems are to be printed as warnings; a file
    /// that fails is still watched.
    static std::pair<Libraries, std::vector<std::string>>
    load(Registry &registry, const std::vector<std::filesystem::path> &dirs);

    /// Every type, in load order.
    std::vector<std::string> types() const;
    /// Whether a file's modification time changed (or it disappeared).
    bool changed() const;
    /// Reloads changed files into the engine's registry and recreates their nodes; one log line per
    /// file. A failed reload keeps the previous types.
    std::vector<std::string> reload_changed(Engine &engine);

private:
    struct File
    {
        std::filesystem::path path;
        std::string module;
        std::optional<std::filesystem::file_time_type> mtime;
        std::vector<std::string> types;
    };
    std::vector<File> files_;
};

} // namespace hy::python
