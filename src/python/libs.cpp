// `.py` node libraries; texts follow rust:crates/hy-python/src/libs.rs.
#include "hy/python/libs.hpp"

#include <algorithm>

#include "hy/python/node.hpp"
#include "hy/python/runtime.hpp"

namespace hy::python {

namespace {

namespace fs = std::filesystem;

std::optional<fs::file_time_type> mtime(const fs::path &p)
{
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    if (ec)
        return std::nullopt;
    return t;
}

bool is_lib(const fs::path &p)
{
    return p.extension() == ".py" && !p.stem().string().starts_with('_');
}

std::vector<fs::path> sorted_entries(const fs::path &dir)
{
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(dir, ec))
        out.push_back(e.path());
    std::ranges::sort(out);
    return out;
}

std::vector<fs::path> find_files(const std::vector<fs::path> &dirs)
{
    std::vector<fs::path> out;
    for (const fs::path &d : dirs)
        for (const fs::path &p : sorted_entries(d)) {
            std::error_code ec;
            if (fs::is_directory(p, ec)) {
                for (const fs::path &f : sorted_entries(p))
                    if (is_lib(f))
                        out.push_back(f);
            } else if (is_lib(p)) {
                out.push_back(p);
            }
        }
    return out;
}

class ClassFactory final : public NodeFactory
{
public:
    ClassFactory(NodeDoc doc, PyRef cls)
        : doc_(std::move(doc))
        , cls_(std::move(cls))
    {}
    const NodeDoc &doc() const override { return doc_; }
    std::expected<Instance, std::string> create(std::span<const Value> args,
                                                const Attrs &attrs) const override
    {
        return create_class_node(cls_, args, attrs);
    }

private:
    NodeDoc doc_;
    PyRef cls_;
};

/// Loads one file; the types it registered, or the full traceback.
std::expected<std::vector<std::string>, std::string>
load_file(Registry &registry, const fs::path &path, const std::string &module)
{
    struct Class
    {
        std::string name, description, category;
        PyRef cls;
    };
    std::vector<Class> classes;
    {
        py::gil_scoped_acquire gil;
        try {
            for (const py::handle cls : load_library(path.string(), module)) {
                const py::object meta = cls.attr("_hy_meta");
                classes.push_back({meta["name"].cast<std::string>(),
                                   meta["description"].cast<std::string>(),
                                   meta["category"].cast<std::string>(),
                                   hold(py::reinterpret_borrow<py::object>(cls))});
            }
        } catch (py::error_already_set &e) {
            return std::unexpected(describe(e).second);
        } catch (const std::exception &e) {
            return std::unexpected(std::string("python: ") + e.what());
        }
    }
    const std::string prefix = path.stem().string();
    std::vector<std::string> types;
    for (Class &c : classes) {
        const std::string full = prefix + "." + c.name;
        registry.register_factory(std::make_shared<ClassFactory>(
            NodeDoc(full, c.category, c.description), std::move(c.cls)));
        types.push_back(full);
    }
    return types;
}

} // namespace

std::pair<Libraries, std::vector<std::string>> Libraries::load(Registry &registry,
                                                               const std::vector<fs::path> &dirs)
{
    Libraries libs;
    std::vector<std::string> problems;
    if (auto ok = init(); !ok) {
        problems.push_back("python: " + ok.error());
        return {std::move(libs), std::move(problems)};
    }
    for (const fs::path &path : find_files(dirs)) {
        File f{path, "hylib_" + path.stem().string(), mtime(path), {}};
        auto types = load_file(registry, path, f.module);
        if (types)
            f.types = std::move(*types);
        else
            problems.push_back(path.string() + ": " + types.error());
        libs.files_.push_back(std::move(f));
    }
    return {std::move(libs), std::move(problems)};
}

std::vector<std::string> Libraries::types() const
{
    std::vector<std::string> out;
    for (const File &f : files_)
        out.insert(out.end(), f.types.begin(), f.types.end());
    return out;
}

bool Libraries::changed() const
{
    return std::ranges::any_of(files_, [](const File &f) { return mtime(f.path) != f.mtime; });
}

std::vector<std::string> Libraries::reload_changed(Engine &engine)
{
    std::vector<std::string> log;
    for (File &f : files_) {
        const auto now = mtime(f.path);
        if (now == f.mtime)
            continue;
        f.mtime = now;
        if (!now) {
            log.push_back("library " + f.path.string() + " was removed; its nodes keep running");
            continue;
        }
        auto types = load_file(engine.registry(), f.path, f.module);
        if (!types) {
            log.push_back("reload " + f.path.string() + " failed:\n" + types.error());
            continue;
        }
        const std::vector<std::string> old = f.types;
        const auto recreated = engine.recreate_nodes([&](const NodeDef &d) {
            return std::ranges::find(*types, d.ty) != types->end() ||
                   std::ranges::find(old, d.ty) != old.end();
        });
        log.push_back("reloaded " + f.path.string() + " (" + std::to_string(types->size()) +
                      " types, " + std::to_string(recreated.size()) + " nodes recreated)");
        f.types = std::move(*types);
    }
    return log;
}

} // namespace hy::python
