#include "hy/engine/library.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <set>
#include <sstream>
#include <toml.hpp>

#include "hy/core/patch.hpp"
#include "hy/core/subpatch.hpp"
#include "hy/engine/engine.hpp"

namespace fs = std::filesystem;

namespace hy {
namespace {

std::string_view trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

std::optional<std::uint64_t> parse_u64(std::string_view s)
{
    if (s.empty())
        return std::nullopt;
    std::uint64_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size())
        return std::nullopt;
    return v;
}

/// Creates the proxy of an abstraction; the graph runs inside it (engine_subpatch.cpp).
class AbstractionFactory final : public NodeFactory
{
public:
    AbstractionFactory(NodeDoc doc, std::shared_ptr<const Graph> graph)
        : doc_(std::move(doc))
        , graph_(std::move(graph))
        , ports_(subpatch::ports(*graph_))
    {}
    const NodeDoc &doc() const override { return doc_; }
    std::expected<Instance, std::string> create(std::span<const Value>,
                                                const Attrs &) const override
    {
        return Instance::make<Proxy>(ports_).with_subpatch(Subpatch{graph_, 1, false});
    }

private:
    NodeDoc doc_;
    std::shared_ptr<const Graph> graph_;
    Ports ports_;
};

bool is_patch_file(const fs::path &p)
{
    return p.extension() == patch_extension && !p.stem().string().starts_with('_');
}

/// `.hyp` files under `dir` (recursively), sorted; `_private.hyp` files are skipped.
void patch_files(const fs::path &dir, std::vector<fs::path> &out)
{
    std::error_code ec;
    std::vector<fs::path> entries;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        entries.push_back(it->path());
    std::ranges::sort(entries);
    for (const fs::path &p : entries) {
        if (fs::is_directory(p, ec))
            patch_files(p, out);
        else if (is_patch_file(p))
            out.push_back(p);
    }
}

std::optional<fs::file_time_type> mtime_of(const fs::path &p)
{
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    return ec ? std::nullopt : std::optional(t);
}

std::expected<Patch, std::string> read_patch(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::unexpected("cannot read the file");
    std::ostringstream ss;
    ss << in.rdbuf();
    auto p = Patch::from_json_str(ss.str());
    if (!p)
        return std::unexpected(p.error().message);
    return std::move(*p);
}

} // namespace

// ------------------------------------------------------------------------------------ versions

std::expected<Version, std::string> Version::parse(std::string_view s)
{
    const auto bad = [&] { return std::unexpected("`" + std::string(s) + "` is not a version"); };
    std::string_view core = trim(s);
    core = core.substr(0, core.find_first_of("-+"));
    if (core.empty())
        return bad();
    std::uint64_t parts[3] = {0, 0, 0};
    std::size_t n = 0;
    std::size_t start = 0;
    while (true) {
        const std::size_t dot = core.find('.', start);
        const std::string_view piece =
            core.substr(start, dot == std::string_view::npos ? dot : dot - start);
        const auto v = parse_u64(piece);
        if (!v || n >= 3)
            return bad();
        parts[n++] = *v;
        if (dot == std::string_view::npos)
            break;
        start = dot + 1;
    }
    return Version{parts[0], parts[1], parts[2]};
}

std::string Version::to_string() const
{
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

std::expected<Requirement, std::string> Requirement::parse(std::string_view s)
{
    Requirement r;
    r.text_ = std::string(trim(s));
    std::size_t pos = 0;
    while (pos <= s.size()) {
        const std::size_t comma = s.find(',', pos);
        const std::string_view part =
            trim(s.substr(pos, comma == std::string_view::npos ? comma : comma - pos));
        pos = comma == std::string_view::npos ? s.size() + 1 : comma + 1;
        if (part.empty() || part == "*")
            continue;
        std::optional<Op> op;
        std::string_view rest = part;
        const auto strip = [&](std::string_view prefix, Op o) {
            if (!op && rest.starts_with(prefix)) {
                op = o;
                rest.remove_prefix(prefix.size());
            }
        };
        strip(">=", Op::Ge);
        strip("<=", Op::Le);
        strip(">", Op::Gt);
        strip("<", Op::Lt);
        strip("=", Op::Eq);
        if (op) {
            auto v = Version::parse(rest);
            if (!v)
                return std::unexpected(v.error());
            r.comparators_.emplace_back(*op, *v);
            continue;
        }
        bool tilde = false;
        if (rest.starts_with('~')) {
            tilde = true;
            rest.remove_prefix(1);
        } else if (rest.starts_with('^')) {
            rest.remove_prefix(1);
        }
        auto v = Version::parse(rest);
        if (!v)
            return std::unexpected(v.error());
        Version upper;
        if (tilde || (v->major == 0 && v->minor > 0))
            upper = {v->major, v->minor + 1, 0};
        else if (v->major == 0)
            upper = {0, 0, v->patch + 1};
        else
            upper = {v->major + 1, 0, 0};
        r.comparators_.emplace_back(Op::Ge, *v);
        r.comparators_.emplace_back(Op::Lt, upper);
    }
    return r;
}

bool Requirement::matches(const Version &v) const
{
    return std::ranges::all_of(comparators_, [&v](const auto &c) {
        const auto o = v <=> c.second;
        switch (c.first) {
        case Op::Ge:
            return o != std::strong_ordering::less;
        case Op::Gt:
            return o == std::strong_ordering::greater;
        case Op::Le:
            return o != std::strong_ordering::greater;
        case Op::Lt:
            return o == std::strong_ordering::less;
        case Op::Eq:
            return o == std::strong_ordering::equal;
        }
        return false;
    });
}

// ----------------------------------------------------------------------------------- manifest

std::expected<Manifest, std::string> Manifest::parse(std::string_view text,
                                                     std::string_view dir_name)
{
    toml::table t;
    try {
        t = toml::parse(text);
    } catch (const toml::parse_error &e) {
        return std::unexpected(std::string(e.description()));
    }
    for (const auto &[key, value] : t)
        if (key != "name" && key != "version" && key != "description" && key != "requires")
            return std::unexpected(
                "unknown field `" + std::string(key.str()) +
                "`, expected one of `name`, `version`, `description`, `requires`");
    const auto string_field =
        [&](std::string_view key) -> std::expected<std::optional<std::string>, std::string> {
        const toml::node *n = t.get(key);
        if (!n)
            return std::optional<std::string>{};
        if (const auto *s = n->as_string())
            return std::optional<std::string>(s->get());
        return std::unexpected(
            "invalid type: " +
            std::string(n->type() == toml::node_type::integer ? "integer" : "value") +
            ", expected a string for key `" + std::string(key) + "`");
    };
    Manifest m;
    auto name = string_field("name");
    auto version = string_field("version");
    auto description = string_field("description");
    if (!name)
        return std::unexpected(name.error());
    if (!version)
        return std::unexpected(version.error());
    if (!description)
        return std::unexpected(description.error());
    if (*version) {
        auto v = Version::parse(**version);
        if (!v)
            return std::unexpected(v.error());
        m.version = *v;
    }
    if (const toml::node *n = t.get("requires")) {
        const auto *arr = n->as_array();
        if (!arr)
            return std::unexpected("invalid type, expected a sequence for key `requires`");
        for (const toml::node &item : *arr) {
            const auto *s = item.as_string();
            if (!s)
                return std::unexpected("invalid type in `requires`, expected a string");
            const std::string_view entry = trim(s->get());
            const std::size_t sp = entry.find_first_of(" \t\r\n");
            const std::string_view dep = sp == std::string_view::npos ? entry : entry.substr(0, sp);
            const std::string_view req =
                sp == std::string_view::npos ? std::string_view{} : trim(entry.substr(sp));
            if (dep.empty())
                return std::unexpected("empty entry in `requires`");
            auto r = Requirement::parse(req);
            if (!r)
                return std::unexpected("requires `" + std::string(dep) + "`: " + r.error());
            m.requires_.emplace_back(std::string(dep), std::move(*r));
        }
    }
    m.name = *name ? **name : std::string(dir_name);
    m.description = *description ? **description : std::string();
    return m;
}

// ------------------------------------------------------------------------------- resolution

std::vector<std::string> resolve_libraries(std::vector<LibraryInfo> &libs)
{
    std::vector<std::string> problems;
    std::map<std::string, std::size_t> by_name;
    for (std::size_t i = 0; i < libs.size(); ++i)
        by_name.emplace(libs[i].name, i); // the first one stays
    // the same name in two places: the first wins
    std::set<std::string> seen;
    for (LibraryInfo &l : libs)
        if (!seen.insert(l.name).second)
            l.disabled = "another library `" + l.name + "` earlier in the search path shadows it";
    // unmet requirements; repeat, because disabling a library can break the ones that need it
    for (bool changed = true; changed;) {
        changed = false;
        for (LibraryInfo &lib : libs) {
            if (lib.disabled)
                continue;
            std::optional<std::string> why;
            for (const auto &[dep, req] : lib.requires_) {
                const auto it = by_name.find(dep);
                if (it == by_name.end()) {
                    why = "requires `" + dep + " " + req.to_string() + "`, which is not installed";
                } else if (libs[it->second].disabled) {
                    why = "requires `" + dep + "`, which is not loaded";
                } else if (!req.matches(libs[it->second].version)) {
                    why = "requires `" + dep + " " + req.to_string() + "`, found version " +
                          libs[it->second].version.to_string();
                }
                if (why)
                    break;
            }
            if (why) {
                lib.disabled = std::move(why);
                changed = true;
            }
        }
    }
    // cycles among the rest
    std::map<std::size_t, int> state;
    std::set<std::size_t> cyclic;
    std::vector<std::size_t> path;
    const auto visit = [&](auto &&self, std::size_t i) -> void {
        const auto st = state.find(i);
        if (st != state.end() && st->second == 2)
            return;
        if (st != state.end() && st->second == 1) {
            if (const auto at = std::ranges::find(path, i); at != path.end())
                cyclic.insert(at, path.end());
            return;
        }
        state[i] = 1;
        path.push_back(i);
        for (const auto &[dep, req] : libs[i].requires_)
            if (const auto j = by_name.find(dep); j != by_name.end())
                self(self, j->second);
        path.pop_back();
        state[i] = 2;
    };
    for (std::size_t i = 0; i < libs.size(); ++i)
        if (!libs[i].disabled) {
            path.clear();
            visit(visit, i);
        }
    if (!cyclic.empty()) {
        std::string names;
        for (const std::size_t i : cyclic)
            names += (names.empty() ? "" : ", ") + libs[i].name;
        problems.push_back("libraries require each other: " + names);
        for (const std::size_t i : cyclic)
            libs[i].disabled = "is part of a dependency cycle";
    }
    return problems;
}

std::string library_type_name(std::optional<std::string_view> prefix, const fs::path &root,
                              const fs::path &file)
{
    std::error_code ec;
    fs::path rel = fs::relative(file, root, ec);
    if (ec || rel.empty())
        rel = file;
    rel.replace_extension();
    std::string joined;
    for (const fs::path &c : rel)
        joined += (joined.empty() ? "" : "/") + c.string();
    return prefix ? std::string(*prefix) + "/" + joined : joined;
}

// ------------------------------------------------------------------------------------- scan

struct Libraries::Found
{
    std::string name; // empty when the file could not be read
    fs::path path;
    Mtime mtime;
    std::optional<std::string> library;
    std::shared_ptr<const Patch> patch;
};

struct Libraries::Scan
{
    std::vector<LibraryInfo> libraries;
    std::vector<Found> found;
    std::vector<std::string> problems;
};

namespace {

using Mtime = std::optional<fs::file_time_type>;

} // namespace

std::map<fs::path, Libraries::Mtime> Libraries::signature(const std::vector<fs::path> &dirs)
{
    std::vector<fs::path> files;
    std::error_code ec;
    for (const fs::path &d : dirs) {
        patch_files(d, files);
        std::vector<fs::path> entries;
        for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
            entries.push_back(it->path() / std::string(manifest_file));
        for (const fs::path &m : entries)
            if (fs::is_regular_file(m, ec))
                files.push_back(m);
    }
    std::map<fs::path, Mtime> out;
    for (const fs::path &f : files)
        out[f] = mtime_of(f);
    return out;
}

Libraries::Scan Libraries::scan(const std::vector<fs::path> &dirs)
{
    Scan out;
    std::vector<std::pair<std::optional<std::size_t>, Found>> raw;

    const auto found = [&out](const fs::path &file, const fs::path &root,
                              std::optional<std::string_view> library) {
        Found f;
        f.path = file;
        f.mtime = mtime_of(file);
        f.library = library ? std::optional<std::string>(std::string(*library)) : std::nullopt;
        auto p = read_patch(file);
        if (p) {
            f.name = library_type_name(library, root, file);
            f.patch = std::make_shared<const Patch>(std::move(*p));
        } else {
            out.problems.push_back(file.string() + ": " + p.error());
            f.patch = std::make_shared<const Patch>();
        }
        return f;
    };

    for (const fs::path &dir : dirs) {
        std::error_code ec;
        std::vector<fs::path> entries;
        fs::directory_iterator it(dir, ec);
        if (ec) {
            out.problems.push_back(dir.string() + ": cannot read the library directory");
            continue;
        }
        for (const fs::directory_iterator end; it != end; it.increment(ec)) {
            if (ec)
                break;
            entries.push_back(it->path());
        }
        std::ranges::sort(entries);
        for (const fs::path &p : entries) {
            if (fs::is_directory(p, ec)) {
                const std::string dir_name = p.filename().string();
                const fs::path manifest_path = p / std::string(manifest_file);
                if (fs::is_regular_file(manifest_path, ec)) {
                    std::ifstream in(manifest_path, std::ios::binary);
                    std::ostringstream ss;
                    ss << in.rdbuf();
                    auto m = Manifest::parse(ss.str(), dir_name);
                    if (!m) {
                        out.problems.push_back(manifest_path.string() + ": " + m.error());
                        continue;
                    }
                    const std::size_t idx = out.libraries.size();
                    LibraryInfo info;
                    info.name = m->name;
                    info.version = m->version;
                    info.description = m->description;
                    info.dir = p;
                    info.requires_ = m->requires_;
                    out.libraries.push_back(std::move(info));
                    std::vector<fs::path> files;
                    patch_files(p, files);
                    for (const fs::path &f : files)
                        raw.emplace_back(idx, found(f, p, m->name));
                } else {
                    std::vector<fs::path> files;
                    patch_files(p, files);
                    for (const fs::path &f : files)
                        raw.emplace_back(std::nullopt, found(f, dir, std::nullopt));
                }
            } else if (is_patch_file(p)) {
                raw.emplace_back(std::nullopt, found(p, dir, std::nullopt));
            }
        }
    }
    for (std::string &p : resolve_libraries(out.libraries))
        out.problems.push_back(std::move(p));
    std::set<std::string> taken;
    for (auto &[lib, f] : raw) {
        if (f.name.empty())
            continue;
        if (lib) {
            if (out.libraries[*lib].disabled)
                continue;
            out.libraries[*lib].abstractions.push_back(f.name);
        }
        if (!taken.insert(f.name).second) {
            out.problems.push_back(f.path.string() + ": `" + f.name +
                                   "` is already defined by an earlier file");
            continue;
        }
        out.found.push_back(std::move(f));
    }
    for (LibraryInfo &l : out.libraries)
        std::ranges::sort(l.abstractions);
    return out;
}

// ----------------------------------------------------------------------------- the loaded set

void Libraries::register_found(Registry &registry, const std::vector<Found> &found,
                               std::vector<std::string> &problems)
{
    for (const Found &f : found) {
        const bool ours = types_.contains(f.name);
        if (!ours && registry.get(f.name)) {
            problems.push_back(f.path.string() + ": `" + f.name +
                               "` is the name of an existing node type and is skipped");
            continue;
        }
        const std::string description = f.patch->meta.description.empty()
                                            ? "abstraction from " + f.path.string()
                                            : f.patch->meta.description;
        NodeDoc doc(f.name, f.library ? *f.library : "abstraction", description);
        doc.args = f.patch->meta.args;
        registry.register_factory(std::make_shared<AbstractionFactory>(
            std::move(doc), std::make_shared<const Graph>(f.patch->graph)));
        types_[f.name] = {f.path, f.mtime};
    }
}

std::pair<Libraries, std::vector<std::string>> Libraries::load(Registry &registry,
                                                               const std::vector<fs::path> &dirs)
{
    Libraries libs;
    libs.dirs_ = dirs;
    Scan sc = scan(dirs);
    std::vector<std::string> problems = std::move(sc.problems);
    for (const LibraryInfo &l : sc.libraries)
        if (l.disabled)
            problems.push_back("library `" + l.name + "` is not loaded: " + *l.disabled);
    libs.register_found(registry, sc.found, problems);
    libs.seen_ = signature(dirs);
    libs.libraries_ = std::move(sc.libraries);
    return {std::move(libs), std::move(problems)};
}

std::vector<std::string> Libraries::types() const
{
    std::vector<std::string> v;
    for (const auto &kv : types_)
        v.push_back(kv.first);
    return v;
}

bool Libraries::changed() const
{
    return signature(dirs_) != seen_;
}

std::vector<std::string> Libraries::reload_changed(Engine &engine)
{
    Scan sc = scan(dirs_);
    std::vector<std::string> log;
    for (std::string &p : sc.problems)
        log.push_back("libraries: " + p);
    std::map<std::string, std::pair<fs::path, Mtime>> now_types;
    for (const Found &f : sc.found)
        now_types[f.name] = {f.path, f.mtime};

    std::set<std::string> touched;
    for (const auto &[name, was] : types_) {
        const auto it = now_types.find(name);
        if (it == now_types.end()) {
            engine.registry().remove(name);
            touched.insert(name);
            log.push_back("abstraction `" + name + "` removed");
        } else if (it->second != was) {
            touched.insert(name);
        }
    }
    for (const auto &[name, v] : now_types)
        if (!types_.contains(name))
            touched.insert(name);
    // a changed library manifest may change what is loaded at all
    const auto now_seen = signature(dirs_);
    bool manifest_changed = false;
    for (const auto &[p, t] : now_seen) {
        const auto old = seen_.find(p);
        if (p.filename() == manifest_file && (old == seen_.end() || old->second != t))
            manifest_changed = true;
    }
    for (const auto &[p, t] : seen_)
        if (p.filename() == manifest_file && !now_seen.contains(p))
            manifest_changed = true;
    if (manifest_changed)
        for (const auto &[name, v] : now_types)
            touched.insert(name);

    std::erase_if(types_, [&now_types](const auto &kv) { return !now_types.contains(kv.first); });
    std::vector<Found> to_register;
    for (const Found &f : sc.found)
        if (touched.contains(f.name))
            to_register.push_back(f);
    std::vector<std::string> problems;
    register_found(engine.registry(), to_register, problems);
    for (std::string &p : problems)
        log.push_back(std::move(p));
    for (const LibraryInfo &l : sc.libraries)
        if (l.disabled)
            log.push_back("library `" + l.name + "` is not loaded: " + *l.disabled);
    seen_ = now_seen;
    libraries_ = std::move(sc.libraries);
    if (!touched.empty()) {
        const std::set<std::string> names = touched;
        const auto n =
            engine.recreate_nodes([&names](const NodeDef &d) { return names.contains(d.ty); })
                .size();
        std::string list;
        for (const std::string &t : touched)
            list += (list.empty() ? "" : ", ") + t;
        log.push_back("reloaded abstractions: " + list + " (" + std::to_string(n) +
                      " node(s) recreated)");
    }
    return log;
}

} // namespace hy
