#include "commands.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "hy/engine/docs.hpp"
#include "hy/engine/engine.hpp"
#include "trace.hpp"

namespace fs = std::filesystem;

namespace hy::hyd {

namespace {

std::expected<std::pair<std::string, Patch>, std::string> read_patch(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        const auto e = read_patch_file(path); // same failure, same text
        return std::unexpected(e ? path.string() + ": cannot read" : e.error());
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    auto patch = Patch::from_json_str(ss.str());
    if (!patch)
        return std::unexpected(path.string() + ": " + patch.error().message);
    return std::pair{ss.str(), std::move(*patch)};
}

} // namespace

std::expected<CommandResult, std::string> check(Registry registry, const fs::path &path)
{
    auto read = read_patch(path);
    if (!read)
        return std::unexpected(read.error());
    Patch patch = std::move(read->second);
    const std::size_t nodes = patch.graph.size();
    const std::size_t conns = patch.graph.connections().size();
    Engine engine(std::move(registry), ClockMode::Virtual);
    const LoadReport report = engine.load(std::move(patch));
    CommandResult r;
    for (const std::string &p : report.problems)
        r.out += path.string() + ": " + p + "\n";
    if (report.problems.empty()) {
        r.out += path.string() + ": ok (" + std::to_string(nodes) + " nodes, " +
                 std::to_string(conns) + " connections)\n";
    }
    r.ok = report.problems.empty();
    return r;
}

std::expected<CommandResult, std::string> fmt(const fs::path &path, bool check_only)
{
    auto read = read_patch(path);
    if (!read)
        return std::unexpected(read.error());
    auto canonical = read->second.to_json_string();
    if (!canonical)
        return std::unexpected(canonical.error().message);
    if (*canonical == read->first)
        return CommandResult{};
    if (check_only)
        return CommandResult{path.string() + ": not canonical\n", false};
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << *canonical;
    out.close();
    if (!out)
        return std::unexpected(path.string() + ": cannot write");
    return CommandResult{path.string() + ": rewritten\n", true};
}

std::expected<DocsResult, std::string> docs(const Registry &registry,
                                            const std::optional<fs::path> &out,
                                            const std::optional<fs::path> &patches)
{
    const auto write_file = [](const fs::path &file,
                               const std::string &text) -> std::expected<void, std::string> {
        std::ofstream f(file, std::ios::binary | std::ios::trunc);
        f << text;
        f.close();
        if (!f)
            return std::unexpected(file.string() + ": cannot write");
        return {};
    };
    const auto make_dir = [](const fs::path &dir) -> std::expected<void, std::string> {
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (ec)
            return std::unexpected(dir.string() + ": " + ec.message());
        return {};
    };
    DocsResult r;
    const std::string md = docs::markdown(registry);
    if (out) {
        if (out->has_parent_path()) {
            if (auto d = make_dir(out->parent_path()); !d)
                return std::unexpected(d.error());
        }
        if (auto w = write_file(*out, md); !w)
            return std::unexpected(w.error());
        r.log += "wrote " + out->string() + "\n";
    } else {
        r.out = md;
    }
    if (patches) {
        if (auto d = make_dir(*patches); !d)
            return std::unexpected(d.error());
        std::size_t n = 0;
        for (const NodeDoc *doc : registry.docs()) {
            const auto patch = docs::help_patch(registry, *doc);
            if (!patch)
                continue;
            const fs::path file = *patches / (docs::file_name(doc->name) + ".hyp");
            const auto text = patch->to_json_string();
            if (!text)
                return std::unexpected(text.error().message);
            if (auto w = write_file(file, *text); !w)
                return std::unexpected(w.error());
            ++n;
        }
        r.log += "wrote " + std::to_string(n) + " help patches to " + patches->string() + "\n";
    }
    return r;
}

std::string describe_libs(const std::vector<fs::path> &dirs, const std::vector<fs::path> &plugins)
{
    const Loaded loaded = build_registry(dirs, plugins);
    std::string out;
    if (dirs.empty()) {
        out += "no library directories: use --lib DIR, HYDRIDAE_LIB_PATH or ./libs\n";
    } else {
        out += "search path:\n";
        for (const fs::path &d : dirs)
            out += "  " + d.string() + "\n";
    }
    const auto &libs = loaded.abstractions.libraries();
    for (const LibraryInfo &lib : libs) {
        out += "\nlibrary " + lib.name + " " + lib.version.to_string();
        if (!lib.description.empty())
            out += " - " + lib.description;
        out += "\n";
        for (const auto &[dep, req] : lib.requires_)
            out += "  requires " + dep + " " + req.to_string() + "\n";
        if (lib.disabled) {
            out += "  NOT LOADED: " + *lib.disabled + "\n";
        } else {
            for (const std::string &a : lib.abstractions)
                out += "  " + a + "\n";
        }
    }
    std::string loose;
    for (const std::string &t : loaded.abstractions.types()) {
        const bool in_lib = std::ranges::any_of(libs, [&](const LibraryInfo &lib) {
            return std::ranges::find(lib.abstractions, t) != lib.abstractions.end();
        });
        if (!in_lib)
            loose += "  " + t + "\n";
    }
    if (!loose.empty())
        out += "\nabstractions:\n" + loose;
#ifdef HYD_WITH_PYTHON
    if (const auto types = loaded.py_libs.types(); !types.empty()) {
        out += "\npython nodes:\n";
        for (const std::string &t : types)
            out += "  " + t + "\n";
    }
#endif
    for (const PluginRecord &p : loaded.plugins) {
        out += "\nplugin " + p.name + " " + p.version + " (" + p.path.string() + ")\n";
        for (const std::string &t : p.types)
            out += "  " + t + "\n";
    }
    for (const std::string &p : loaded.problems)
        out += "\nwarning: " + p + "\n";
    return out;
}

std::string list_nodes(const Registry &registry, const std::optional<std::string> &category)
{
    auto docs = registry.docs();
    std::ranges::sort(docs, [](const NodeDoc *a, const NodeDoc *b) {
        return std::tie(a->category, a->name) < std::tie(b->category, b->name);
    });
    std::string out;
    std::string_view last_cat;
    for (const NodeDoc *d : docs) {
        if (category && *category != d->category)
            continue;
        if (d->category != last_cat) {
            out += "\n[" + d->category + "]\n";
            last_cat = d->category;
        }
        std::string head = d->name;
        if (!d->aliases.empty()) {
            head += " (";
            for (std::size_t i = 0; i < d->aliases.size(); ++i)
                head += (i ? ", " : "") + d->aliases[i];
            head += ")";
        }
        if (!d->args.empty())
            head += " " + d->args;
        out += "  " + head + "\n      " + d->description + "\n";
    }
    return out;
}

} // namespace hy::hyd
