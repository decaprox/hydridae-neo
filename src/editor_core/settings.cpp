#include "hy/editor_core/settings.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

namespace hy::editor {

namespace fs = std::filesystem;

fs::path Settings::default_path()
{
    fs::path base;
    if (const char *x = std::getenv("XDG_CONFIG_HOME"); x && *x && fs::path(x).is_absolute()) {
        base = x;
    } else if (const char *h = std::getenv("HOME"); h && *h) {
        base = fs::path(h) / ".config";
    } else {
        base = ".config";
    }
    return base / "hydridae" / "editor.json";
}

Settings Settings::load(const fs::path &path)
{
    Settings s;
    std::ifstream in(path);
    if (!in)
        return s;
    try {
        std::stringstream ss;
        ss << in.rdbuf();
        const auto j = nlohmann::json::parse(ss.str());
        if (!j.is_object())
            return s;
        if (j.contains("addr") && j["addr"].is_string())
            s.addr = j["addr"];
        if (j.contains("name") && j["name"].is_string())
            s.name = j["name"];
        if (j.contains("want_edit") && j["want_edit"].is_boolean())
            s.want_edit = j["want_edit"];
        if (j.contains("recent") && j["recent"].is_array())
            for (const auto &r : j["recent"])
                if (r.is_string())
                    s.recent.push_back(r);
        if (j.contains("theme") && j["theme"].is_string())
            s.theme = j["theme"];
        if (j.contains("scale") && j["scale"].is_number())
            s.scale = j["scale"];
    } catch (...) {
        return Settings{};
    }
    return s;
}

bool Settings::save(const fs::path &path) const
{
    nlohmann::ordered_json j;
    j["addr"] = addr;
    j["name"] = name;
    j["want_edit"] = want_edit;
    j["recent"] = recent;
    j["theme"] = theme;
    j["scale"] = scale;
    std::error_code ec;
    if (path.has_parent_path())
        fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    out << j.dump(2) << '\n';
    return static_cast<bool>(out);
}

std::string Settings::client_name() const
{
    if (!name.empty())
        return name;
    if (const char *u = std::getenv("USER"); u && *u)
        return u;
    return "editor";
}

void Settings::remember(const std::string &address)
{
    std::erase(recent, address);
    recent.insert(recent.begin(), address);
    if (recent.size() > 8)
        recent.resize(8);
}

} // namespace hy::editor
