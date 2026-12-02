// The plugin loader and the node that stands for a plugin's instance (ADR-0014).
#include "hy/plugin/host.hpp"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <set>
#include <system_error>

#include "hy/plugin/hy_plugin.h"
#include "hy/plugin/ports_json.hpp"
#include "hy/plugin/values.hpp"
#include "hy/sys/dynlib.hpp"

namespace hy::plugin {

struct Library
{
    sys::DynLib lib;
    const HyPluginInfo *info = nullptr;
    std::filesystem::path path; // as the user gave it (messages)
};

namespace {

using LibPtr = std::shared_ptr<const Library>;

std::string text(HyStr s)
{
    return std::string(view(s));
}

/// What a plugin thread sends to its node through emit_async.
struct AsyncEmit
{
    std::uint32_t outlet = 0;
    std::expected<Value, std::string> value;
};

/// The host side of one node instance: what HyHost::ctx points to. Lives until after destroy.
struct NodeHost
{
    HyHost host{};
    LibPtr lib;
    const HyNodeType *type = nullptr;
    Ctx *ctx = nullptr; // set during a call into the plugin
    NodeSender sender;
    std::atomic<bool> started{false};
    // Calls during `create` (no Ctx yet), replayed in on_start.
    std::vector<std::string> posts;
    std::optional<std::string> error, status;

    NodeHost(LibPtr l, const HyNodeType *t)
        : lib(std::move(l))
        , type(t)
    {
        host.abi_version = HY_ABI_VERSION;
        host.ctx = this;
        host.emit = &emit;
        host.post = &post;
        host.error = &error_fn;
        host.set_status = &set_status;
        host.schedule = &schedule;
        host.cancel = &cancel;
        host.emit_async = &emit_async;
    }

    static NodeHost &self(void *c) { return *static_cast<NodeHost *>(c); }

    static void emit(void *c, std::uint32_t outlet, const HyValue *v) noexcept
    {
        NodeHost &h = self(c);
        if (!h.ctx || !v)
            return; // outside a call: dropped (ADR-0014)
        try {
            auto value = from_hy(*v);
            if (value)
                h.ctx->emit(outlet, std::move(*value));
            else
                h.ctx->error(value.error());
        } catch (...) {
        }
    }
    static void post(void *c, HyStr t) noexcept
    {
        NodeHost &h = self(c);
        try {
            if (h.ctx)
                h.ctx->post(text(t));
            else
                h.posts.push_back(text(t));
        } catch (...) {
        }
    }
    static void error_fn(void *c, HyStr t) noexcept
    {
        NodeHost &h = self(c);
        try {
            if (h.ctx)
                h.ctx->error(text(t));
            else
                h.error = text(t);
        } catch (...) {
        }
    }
    static void set_status(void *c, HyStr t) noexcept
    {
        NodeHost &h = self(c);
        try {
            if (h.ctx)
                h.ctx->set_status(text(t));
            else
                h.status = text(t);
        } catch (...) {
        }
    }
    static std::uint64_t schedule(void *c, std::uint64_t delay_ns, std::uint64_t token) noexcept
    {
        NodeHost &h = self(c);
        if (!h.ctx)
            return 0;
        const auto ns = std::min<std::uint64_t>(delay_ns, INT64_MAX);
        return h.ctx->schedule_in(std::chrono::nanoseconds(static_cast<std::int64_t>(ns)), token).v;
    }
    static void cancel(void *c, std::uint64_t timer) noexcept
    {
        NodeHost &h = self(c);
        if (h.ctx)
            h.ctx->cancel(TimerId{timer});
    }
    static bool emit_async(void *c, std::uint32_t outlet, const HyValue *v) noexcept
    {
        NodeHost &h = self(c);
        if (!v || !h.started.load(std::memory_order_acquire))
            return false;
        try {
            return h.sender.send_value(AsyncEmit{outlet, from_hy(*v)});
        } catch (...) {
            return false;
        }
    }
};

/// Sets NodeHost::ctx for the duration of a call into the plugin.
class Call
{
public:
    Call(NodeHost &h, Ctx &ctx) noexcept
        : h_(h)
    {
        h_.ctx = &ctx;
    }
    ~Call() { h_.ctx = nullptr; }
    Call(const Call &) = delete;
    Call &operator=(const Call &) = delete;

private:
    NodeHost &h_;
};

class PluginNode final : public Node
{
public:
    PluginNode(std::unique_ptr<NodeHost> h, void *instance)
        : h_(std::move(h))
        , inst_(instance)
    {}
    ~PluginNode() override
    {
        h_->started.store(false, std::memory_order_release); // emit_async says "gone" from now on
        h_->type->destroy(inst_);
    }

    void on_start(Ctx &ctx) override
    {
        h_->sender = ctx.sender();
        h_->started.store(true, std::memory_order_release);
        for (std::string &p : std::exchange(h_->posts, {}))
            ctx.post(std::move(p));
        if (h_->status)
            ctx.set_status(*std::exchange(h_->status, std::nullopt));
        if (h_->error)
            ctx.error(*std::exchange(h_->error, std::nullopt));
        if (h_->type->on_start) {
            Call call(*h_, ctx);
            h_->type->on_start(inst_);
        }
    }
    void on_input(Ctx &ctx, std::size_t inlet, Value v) override
    {
        ValueView view(v);
        Call call(*h_, ctx);
        h_->type->on_input(inst_, static_cast<std::uint32_t>(inlet), view.get());
    }
    void on_timer(Ctx &ctx, std::uint64_t token) override
    {
        if (!h_->type->on_timer)
            return;
        Call call(*h_, ctx);
        h_->type->on_timer(inst_, token);
    }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &v) override
    {
        if (!h_->type->on_attr)
            return false;
        ValueView view(v);
        Call call(*h_, ctx);
        return h_->type->on_attr(inst_, hy_str(name), view.get());
    }
    std::optional<Value> save_state() override
    {
        if (!h_->type->save_state)
            return std::nullopt;
        std::optional<Value> state;
        h_->type->save_state(inst_, &state, [](void *sink, const HyValue *v) {
            auto *out = static_cast<std::optional<Value> *>(sink);
            if (v && !*out)
                if (auto value = from_hy(*v))
                    *out = std::move(*value);
        });
        return state;
    }
    void load_state(Ctx &ctx, Value v) override
    {
        if (!h_->type->load_state)
            return;
        ValueView view(v);
        Call call(*h_, ctx);
        h_->type->load_state(inst_, view.get());
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const AsyncEmit *e = payload_cast<AsyncEmit>(msg)) {
            if (e->value)
                ctx.emit(e->outlet, *e->value);
            else
                ctx.error(e->value.error());
        }
    }

private:
    std::unique_ptr<NodeHost> h_; // keeps the library loaded until after destroy
    void *inst_;
};

class PluginFactory final : public NodeFactory
{
public:
    PluginFactory(NodeDoc doc, LibPtr lib, const HyNodeType *type)
        : doc_(std::move(doc))
        , lib_(std::move(lib))
        , type_(type)
    {}
    const NodeDoc &doc() const override { return doc_; }
    const Library *library() const noexcept { return lib_.get(); }

    std::expected<Instance, std::string> create(std::span<const Value> args,
                                                const Attrs &attrs) const override
    {
        std::vector<std::unique_ptr<ValueView>> views;
        std::vector<HyValue> hy_args;
        for (const Value &a : args) {
            views.push_back(std::make_unique<ValueView>(a));
            hy_args.push_back(*views.back()->get());
        }
        std::map<Symbol, Value> attr_dict;
        for (const auto &[k, v] : attrs)
            attr_dict.insert_or_assign(Symbol::intern(k), v);
        const Value attr_value = Value::dict(std::move(attr_dict));
        const ValueView attr_view(attr_value);

        auto host = std::make_unique<NodeHost>(lib_, type_);
        HyCreated out{};
        type_->create(&host->host, hy_args.data(), hy_args.size(), attr_view.get(), &out);
        const auto take = [this](HyOwned &s) {
            std::string t(reinterpret_cast<const char *>(s.ptr), s.ptr ? s.len : 0);
            if (s.ptr)
                lib_->info->free_str(s);
            s = HyOwned{};
            return t;
        };
        std::string error = take(out.error);
        std::string ports_json = take(out.ports_json);
        if (!out.instance)
            return std::unexpected(error.empty() ? "the plugin could not create the node" : error);
        auto ports = ports_from_json(ports_json);
        if (!ports) {
            type_->destroy(out.instance);
            return std::unexpected("the plugin returned invalid ports: " + ports.error());
        }
        return Instance(std::make_unique<PluginNode>(std::move(host), out.instance),
                        std::move(*ports))
            .with_policy(Policy::Any);
    }

private:
    NodeDoc doc_;
    LibPtr lib_;
    const HyNodeType *type_;
};

std::expected<LibPtr, std::string> open_library(const std::filesystem::path &file,
                                                const std::filesystem::path &shown)
{
    const std::string name = shown.string();
    auto lib = sys::DynLib::open(file);
    if (!lib)
        return std::unexpected(name + ": " + lib.error());
    auto *version_fn = reinterpret_cast<HyAbiVersionFn>(lib->symbol("hy_plugin_abi_version"));
    if (!version_fn)
        return std::unexpected(name + ": not a Hydridae plugin (no hy_plugin_abi_version)");
    // The version first: the rest of the layout may differ in another version.
    if (auto e = check_abi(version_fn()))
        return std::unexpected(name + ": " + *e);
    auto *describe_fn = reinterpret_cast<HyDescribeFn>(lib->symbol("hy_plugin_describe"));
    if (!describe_fn)
        return std::unexpected(name + ": not a Hydridae plugin (no hy_plugin_describe)");
    const HyPluginInfo *info = describe_fn();
    if (!info)
        return std::unexpected(name + ": no plugin description");
    if (auto e = check_abi(info->abi_version))
        return std::unexpected(name + ": " + *e);
    if (!info->free_str || (info->node_count && !info->nodes))
        return std::unexpected(name + ": the plugin description is incomplete");
    for (std::size_t i = 0; i < info->node_count; ++i) {
        const HyNodeType &t = info->nodes[i];
        if (!t.create || !t.on_input || !t.destroy || !t.name.len)
            return std::unexpected(name + ": node type " + std::to_string(i) +
                                   " lacks a name, create, on_input or destroy");
    }
    return std::make_shared<const Library>(Library{std::move(*lib), info, shown});
}

/// Whether `f` is a factory of a plugin loaded through `owned` (one of a Host's libraries).
bool owned_by(const std::shared_ptr<const NodeFactory> &f, const std::set<const Library *> &owned)
{
    const auto *pf = dynamic_cast<const PluginFactory *>(f.get());
    return pf && owned.contains(pf->library());
}

/// Registers the types of `lib`. A name that is free, or held by a library in `replace`, is
/// taken; any other name is skipped.
PluginInfo register_types(Registry &registry, const LibPtr &lib,
                          const std::set<const Library *> &replace)
{
    const HyPluginInfo &info = *lib->info;
    PluginInfo out{lib->path, text(info.name), text(info.version), {}, {}};
    for (std::size_t i = 0; i < info.node_count; ++i) {
        const HyNodeType &t = info.nodes[i];
        NodeDoc doc(view(t.name), view(t.category), view(t.description));
        doc.args = text(t.args);
        const auto existing = registry.get(doc.name);
        if (existing && !owned_by(existing, replace)) {
            out.skipped.push_back(doc.name);
            continue;
        }
        out.types.push_back(doc.name);
        registry.register_factory(std::make_shared<PluginFactory>(std::move(doc), lib, &t));
    }
    return out;
}

} // namespace

std::optional<std::string> check_abi(std::uint32_t found)
{
    if (found == HY_ABI_VERSION)
        return std::nullopt;
    return "the plugin uses plugin ABI version " + std::to_string(found) + ", this engine uses " +
           std::to_string(HY_ABI_VERSION) + ": rebuild it against the same hy_plugin.h";
}

std::expected<PluginInfo, std::string> load(Registry &registry, const std::filesystem::path &path)
{
    auto lib = open_library(path, path);
    if (!lib)
        return std::unexpected(lib.error());
    return register_types(registry, *lib, {});
}

// ------------------------------------------------------------------------------------- Host

struct Host::Entry
{
    std::filesystem::path path;
    std::filesystem::path mapped; // the private copy the current version was opened from
    std::filesystem::file_time_type mtime;
    std::uintmax_t size = 0;
    LibPtr lib;
    std::vector<std::string> types;
    std::size_t info = 0; // index in infos_
};

namespace {

struct FileStamp
{
    std::filesystem::file_time_type mtime;
    std::uintmax_t size = 0;
};

std::optional<FileStamp> stamp(const std::filesystem::path &p)
{
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(p, ec);
    if (ec)
        return std::nullopt;
    const auto s = std::filesystem::file_size(p, ec);
    if (ec)
        return std::nullopt;
    return FileStamp{t, s};
}

/// A private copy of `p` (dlopen of a path already open returns the old library).
std::expected<std::filesystem::path, std::string> temp_copy(const std::filesystem::path &p)
{
    static std::atomic<unsigned> counter{0};
    std::error_code ec;
    auto dir = std::filesystem::temp_directory_path(ec);
    if (ec)
        return std::unexpected("no temporary directory: " + ec.message());
    const auto copy = dir / ("hy-plugin-" + std::to_string(::getpid()) + "-" +
                             std::to_string(counter++) + "-" + p.filename().string());
    std::filesystem::copy_file(p, copy, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
        return std::unexpected("cannot copy: " + ec.message());
    return copy;
}

} // namespace

std::expected<PluginInfo, std::string> Host::load(Engine &engine, const std::filesystem::path &path)
{
    const auto st = stamp(path);
    // From a private copy, so that the file may be overwritten in place while it is loaded.
    auto copy = temp_copy(path);
    if (!copy)
        return std::unexpected(path.string() + ": " + copy.error());
    auto lib = open_library(*copy, path);
    std::error_code ec;
    std::filesystem::remove(*copy, ec); // the mapping stays valid
    if (!lib)
        return std::unexpected(lib.error());
    PluginInfo info = register_types(engine.registry(), *lib, {});
    auto e = std::make_shared<Entry>();
    e->path = path;
    e->mapped = *copy;
    if (st) {
        e->mtime = st->mtime;
        e->size = st->size;
    }
    e->lib = *lib;
    e->types = info.types;
    e->info = infos_.size();
    entries_.push_back(std::move(e));
    infos_.push_back(info);
    return info;
}

const std::filesystem::path &Host::mapped_file(std::size_t plugin) const
{
    return entries_.at(plugin)->mapped;
}

std::vector<std::string> Host::reload_changed(Engine &engine)
{
    std::vector<std::string> log;
    for (const auto &e : entries_) {
        const auto st = stamp(e->path);
        if (!st || (st->mtime == e->mtime && st->size == e->size))
            continue;
        e->mtime = st->mtime; // a failed reload is not retried until the file changes again
        e->size = st->size;
        const std::string shown = "plugin " + e->path.string();
        auto copy = temp_copy(e->path);
        if (!copy) {
            log.push_back(shown + ": reload failed: " + copy.error());
            continue;
        }
        auto lib = open_library(*copy, e->path);
        std::error_code ec;
        std::filesystem::remove(*copy, ec); // the mapping stays valid
        if (!lib) {
            log.push_back(shown + ": reload failed: " + lib.error());
            continue;
        }
        Registry &registry = engine.registry();
        // Types the old version had: drop those still ours (a vanished type becomes a stub).
        std::set<const Library *> old{e->lib.get()};
        std::set<std::string> affected(e->types.begin(), e->types.end());
        for (const std::string &t : e->types)
            if (const auto f = registry.get(t); f && owned_by(f, old))
                registry.remove(t);
        PluginInfo info = register_types(registry, *lib, old);
        affected.insert(info.types.begin(), info.types.end());
        e->lib = *lib;
        e->mapped = *copy;
        e->types = info.types;
        infos_[e->info] = info;
        const auto recreated = engine.recreate_nodes(
            [&affected](const NodeDef &d) { return affected.contains(d.ty); });
        log.push_back(shown + ": reloaded " + info.name + " " + info.version + " (" +
                      std::to_string(info.types.size()) + " types, " +
                      std::to_string(recreated.size()) + " nodes)");
    }
    return log;
}

} // namespace hy::plugin
