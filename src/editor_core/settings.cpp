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
        if (j.contains("lock_key") && j["lock_key"].is_string() &&
            !j["lock_key"].get<std::string>().empty())
            s.lock_key = j["lock_key"];
        if (j.contains("layout") && j["layout"].is_object())
            for (const auto &[id, w] : j["layout"].items()) {
                if (!w.is_object())
                    continue;
                WindowLayout l;
                const auto num = [&w](const char *k, int &out) {
                    if (w.contains(k) && w[k].is_number_integer())
                        out = w[k].get<int>();
                };
                const auto flag = [&w](const char *k, bool &out) {
                    if (w.contains(k) && w[k].is_boolean())
                        out = w[k].get<bool>();
                };
                l.placed = w.contains("x") && w.contains("y") && w.contains("w") && w.contains("h");
                num("x", l.x), num("y", l.y), num("w", l.w), num("h", l.h);
                l.placed = l.placed && l.w > 0 && l.h > 0;
                flag("visible", l.visible), flag("collapsed", l.collapsed),
                    flag("pinned", l.pinned);
                s.layout[id] = l;
            }
        if (j.contains("bookmarks") && j["bookmarks"].is_array())
            for (const auto &b : j["bookmarks"])
                if (b.is_string())
                    s.bookmarks.push_back(b);
        if (j.contains("recent_dirs") && j["recent_dirs"].is_array())
            for (const auto &b : j["recent_dirs"])
                if (b.is_string())
                    s.recent_dirs.push_back(b);
        if (j.contains("recent_local_dirs") && j["recent_local_dirs"].is_array())
            for (const auto &b : j["recent_local_dirs"])
                if (b.is_string())
                    s.recent_local_dirs.push_back(b);
        if (j.contains("window") && j["window"].is_string())
            s.window = j["window"];
        if (j.contains("compress") && j["compress"].is_boolean())
            s.compress = j["compress"];
        if (j.contains("max_rate_hz") && j["max_rate_hz"].is_number() &&
            j["max_rate_hz"].get<double>() >= 0)
            s.max_rate_hz = j["max_rate_hz"];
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
    if (lock_key != default_lock_key) // new optional keys come last, and only when set
        j["lock_key"] = lock_key;
    if (!layout.empty()) { // new optional keys come last; the ones above keep their order
        nlohmann::ordered_json l = nlohmann::ordered_json::object();
        for (const auto &[id, w] : layout) {
            nlohmann::ordered_json o;
            if (w.placed) {
                o["x"] = w.x;
                o["y"] = w.y;
                o["w"] = w.w;
                o["h"] = w.h;
            }
            o["visible"] = w.visible;
            o["collapsed"] = w.collapsed;
            o["pinned"] = w.pinned;
            l[id] = std::move(o);
        }
        j["layout"] = std::move(l);
    }
    if (!bookmarks.empty())
        j["bookmarks"] = bookmarks;
    if (!recent_dirs.empty())
        j["recent_dirs"] = recent_dirs;
    if (!recent_local_dirs.empty())
        j["recent_local_dirs"] = recent_local_dirs;
    if (!window.empty())
        j["window"] = window;
    if (compress)
        j["compress"] = compress;
    if (max_rate_hz > 0)
        j["max_rate_hz"] = max_rate_hz;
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
