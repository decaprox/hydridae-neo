#include "engine_settings.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

namespace hy::hyd {

namespace fs = std::filesystem;

fs::path engine_file_path()
{
    if (const char *p = std::getenv("HYD_SETTINGS"); p && *p)
        return p;
    fs::path base;
    if (const char *x = std::getenv("XDG_CONFIG_HOME"); x && *x && fs::path(x).is_absolute())
        base = x;
    else if (const char *h = std::getenv("HOME"); h && *h)
        base = fs::path(h) / ".config";
    else
        base = ".config";
    return base / "hydridae" / "hyd.json";
}

EngineFile load_engine_file(const fs::path &path)
{
    EngineFile f;
    std::ifstream in(path);
    if (!in)
        return f;
    try {
        std::stringstream ss;
        ss << in.rdbuf();
        const auto j = nlohmann::json::parse(ss.str());
        if (!j.is_object())
            return f;
        if (j.contains("python_venv") && j["python_venv"].is_string())
            f.python_venv = j["python_venv"];
        if (j.contains("python_timeout_ms") && j["python_timeout_ms"].is_number_unsigned())
            f.python_timeout_ms = j["python_timeout_ms"];
        if (j.contains("lsp_command") && j["lsp_command"].is_string())
            f.lsp_command = j["lsp_command"];
        if (j.contains("lib_dirs") && j["lib_dirs"].is_array())
            for (const auto &d : j["lib_dirs"])
                if (d.is_string() && !d.get<std::string>().empty())
                    f.lib_dirs.push_back(d);
    } catch (...) {
        return EngineFile{};
    }
    return f;
}

bool save_engine_file(const fs::path &path, const EngineFile &f)
{
    nlohmann::ordered_json j;
    j["python_venv"] = f.python_venv;
    j["python_timeout_ms"] = f.python_timeout_ms;
    j["lsp_command"] = f.lsp_command;
    j["lib_dirs"] = f.lib_dirs;
    std::error_code ec;
    if (path.has_parent_path())
        fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    out << j.dump(2) << '\n';
    return static_cast<bool>(out);
}

} // namespace hy::hyd
