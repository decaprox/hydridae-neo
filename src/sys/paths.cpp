#include "hy/sys/paths.hpp"

#include <cstdlib>

namespace hy::sys {

std::optional<std::string> getenv_string(const char *name)
{
    const char *v = std::getenv(name);
    if (v == nullptr)
        return std::nullopt;
    return std::string(v);
}

std::optional<std::filesystem::path> home_dir()
{
    auto h = getenv_string("HOME");
    if (!h || h->empty())
        return std::nullopt;
    return std::filesystem::path(*h);
}

std::filesystem::path config_dir()
{
    if (auto x = getenv_string("XDG_CONFIG_HOME")) {
        std::filesystem::path p(*x);
        if (!p.empty() && p.is_absolute())
            return p / "hydridae";
    }
    if (auto h = home_dir())
        return *h / ".config" / "hydridae";
    return {};
}

std::vector<std::filesystem::path> split_path_list(std::string_view list)
{
    std::vector<std::filesystem::path> out;
    while (!list.empty()) {
        const auto pos = list.find(':');
        const auto item = list.substr(0, pos);
        if (!item.empty())
            out.emplace_back(std::string(item));
        if (pos == std::string_view::npos)
            break;
        list.remove_prefix(pos + 1);
    }
    return out;
}

} // namespace hy::sys
