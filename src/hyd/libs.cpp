#include "libs.hpp"

#include <cstdlib>

#include "hy/nodes_std/nodes_std.hpp"

namespace fs = std::filesystem;

namespace hy::hyd {

std::vector<fs::path> lib_dirs(const std::vector<fs::path> &given)
{
    std::vector<fs::path> dirs;
    if (given.empty()) {
        std::error_code ec;
        if (fs::is_directory("libs", ec))
            dirs.emplace_back("libs");
    } else {
        dirs = given;
    }
    if (const char *env = std::getenv("HYDRIDAE_LIB_PATH")) {
        const std::string_view s = env;
        std::size_t pos = 0;
        while (pos <= s.size()) {
            const std::size_t colon = s.find(':', pos);
            const std::string_view part =
                s.substr(pos, colon == std::string_view::npos ? colon : colon - pos);
            if (!part.empty())
                dirs.emplace_back(std::string(part));
            if (colon == std::string_view::npos)
                break;
            pos = colon + 1;
        }
    }
    return dirs;
}

Loaded build_registry(const std::vector<fs::path> &dirs)
{
    Loaded l;
    nodes_std::register_all(l.registry);
    if (!dirs.empty()) {
        // Python libraries (`.py`) come with M7; for now they are ignored, as in a build without
        // it.
        l.problems.emplace_back("built without Python support: .py libraries are ignored");
        auto [abs, problems] = Libraries::load(l.registry, dirs);
        l.abstractions = std::move(abs);
        for (std::string &p : problems)
            l.problems.push_back(std::move(p));
    }
    return l;
}

} // namespace hy::hyd
