#include "libs.hpp"

#include <cstdlib>

#include <string_view>

#include "devices.hpp"
#ifdef HYD_WITH_PYTHON
#include "hy/python/node.hpp"
#endif
#include "hy/nodes_std/nodes_std.hpp"
#ifdef HYD_WITH_PLUGINS
#include "hy/plugin/host.hpp"
#endif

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

std::vector<fs::path> plugin_paths(const std::vector<fs::path> &given)
{
    if (!given.empty())
        return given;
    std::vector<fs::path> out;
    const char *env = std::getenv("HYDRIDAE_PLUGINS");
    if (!env)
        return out;
    std::string_view rest(env);
    while (!rest.empty()) {
        const auto colon = rest.find(':');
        const std::string_view part = rest.substr(0, colon);
        if (!part.empty())
            out.emplace_back(part);
        if (colon == std::string_view::npos)
            break;
        rest.remove_prefix(colon + 1);
    }
    return out;
}

Loaded build_registry(const std::vector<fs::path> &dirs, const std::vector<fs::path> &plugins)
{
    Loaded l;
    nodes_std::register_all(l.registry);
#ifdef HYD_WITH_PYTHON
    python::register_nodes(l.registry);
#endif
    register_devices(l.registry);
#ifdef HYD_WITH_PLUGINS
    for (const fs::path &path : plugins) {
        auto info = plugin::load(l.registry, path);
        if (!info) {
            l.problems.push_back(info.error());
            continue;
        }
        for (const std::string &name : info->skipped)
            l.problems.push_back(path.string() + ": node type `" + name +
                                 "` already exists and is skipped");
        l.plugins.push_back({info->path, info->name, info->version, info->types});
    }
#else
    if (!plugins.empty())
        l.problems.emplace_back("built without plugin support: --plugin is ignored");
#endif
    if (!dirs.empty()) {
#ifdef HYD_WITH_PYTHON
        auto [py, py_problems] = python::Libraries::load(l.registry, dirs);
        l.py_libs = std::move(py);
        for (std::string &p : py_problems)
            l.problems.push_back(std::move(p));
#else
        l.problems.emplace_back("built without Python support: .py libraries are ignored");
#endif
        auto [abs, problems] = Libraries::load(l.registry, dirs);
        l.abstractions = std::move(abs);
        for (std::string &p : problems)
            l.problems.push_back(std::move(p));
    }
    return l;
}

} // namespace hy::hyd
