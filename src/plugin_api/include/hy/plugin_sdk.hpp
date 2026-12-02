// The C++ SDK for Hydridae plugins (ADR-0014, 07 §2). Header-only; depends on hy_plugin.h and
// hy::core.
//
// A node type is a movable class:
//
//   struct Scale {
//       static std::expected<std::pair<Scale, hy::Ports>, std::string>
//       create(std::span<const hy::Value> args, const hy::Attrs &attrs);
//       void on_input(hy::plugin::Host &host, std::size_t inlet, const hy::Value &v);
//       // optional:
//       void on_start(hy::plugin::Host &host);
//       void on_timer(hy::plugin::Host &host, std::uint64_t token);
//       bool on_attr(hy::plugin::Host &host, std::string_view name, const hy::Value &v);
//       std::optional<hy::Value> save_state();
//       void load_state(hy::plugin::Host &host, const hy::Value &state);
//   };
//   HY_EXPORT_PLUGIN("mine", "0.1.0", (Scale, "mine.scale", "mine", "Multiplies.", "[factor=2]"))
//
// The destructor is `destroy`: it must stop the node's own threads. An exception never crosses the
// boundary: it becomes the node's error.
#pragma once

#include <chrono>
#include <cstdint>
#include <cstring>
#include <exception>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "hy/core/ports.hpp"
#include "hy/core/value.hpp"
#include "hy/plugin/hy_plugin.h"
#include "hy/plugin/ports_json.hpp"
#include "hy/plugin/values.hpp"

#define HY_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))

namespace hy::plugin {

/// Sends values to the node's outlets from any thread, between on_start and the end of the
/// node's destruction. Copyable.
class AsyncEmitter
{
public:
    explicit AsyncEmitter(const HyHost *host = nullptr) noexcept
        : host_(host)
    {}
    /// False when the node or the engine is gone (then stop sending).
    bool emit(std::size_t outlet, const Value &v) const
    {
        if (!host_)
            return false;
        ValueView view(v);
        return host_->emit_async(host_->ctx, static_cast<std::uint32_t>(outlet), view.get());
    }
    template <class T>
    bool emit(std::size_t outlet, T &&x) const
        requires(!std::is_same_v<std::decay_t<T>, Value>)
    {
        return emit(outlet, Value::from(std::forward<T>(x)));
    }

private:
    const HyHost *host_;
};

/// What a node may do during a call into it (the scheduler thread).
class Host
{
public:
    explicit Host(const HyHost *host) noexcept
        : host_(host)
    {}

    void emit(std::size_t outlet, const Value &v) const
    {
        ValueView view(v);
        host_->emit(host_->ctx, static_cast<std::uint32_t>(outlet), view.get());
    }
    template <class T>
    void emit(std::size_t outlet, T &&x) const
        requires(!std::is_same_v<std::decay_t<T>, Value>)
    {
        emit(outlet, Value::from(std::forward<T>(x)));
    }
    void post(std::string_view text) const { host_->post(host_->ctx, hy_str(text)); }
    void error(std::string_view text) const { host_->error(host_->ctx, hy_str(text)); }
    void set_status(std::string_view text) const { host_->set_status(host_->ctx, hy_str(text)); }
    /// on_timer(token) after `delay` of the engine's (logical) time. Returns the timer's id.
    std::uint64_t schedule(std::chrono::nanoseconds delay, std::uint64_t token) const
    {
        const auto ns = delay.count() < 0 ? 0 : static_cast<std::uint64_t>(delay.count());
        return host_->schedule(host_->ctx, ns, token);
    }
    void cancel(std::uint64_t timer) const { host_->cancel(host_->ctx, timer); }
    AsyncEmitter async_emitter() const noexcept { return AsyncEmitter(host_); }

private:
    const HyHost *host_;
};

namespace sdk {

inline HyOwned owned(std::string_view s)
{
    HyOwned o{nullptr, s.size(), s.size()};
    o.ptr = new std::uint8_t[s.size() + 1];
    if (!s.empty())
        std::memcpy(o.ptr, s.data(), s.size());
    return o;
}

inline void free_str(HyOwned s) noexcept
{
    delete[] s.ptr;
}

inline std::string what(std::exception_ptr e)
{
    try {
        std::rethrow_exception(std::move(e));
    } catch (const std::exception &x) {
        return std::string("the plugin panicked: ") + x.what();
    } catch (...) {
        return "the plugin panicked";
    }
}

template <class T>
struct Holder
{
    Host host;
    T node;
};

template <class T>
struct Adapter
{
    using H = Holder<T>;

    /// Runs `f`; an exception becomes the node's error.
    template <class F>
    static void guarded(H *h, F &&f) noexcept
    {
        try {
            std::forward<F>(f)();
        } catch (...) {
            try {
                h->host.error(what(std::current_exception()));
            } catch (...) {
            }
        }
    }

    static void create(const HyHost *host, const HyValue *args, std::size_t nargs,
                       const HyValue *attrs, HyCreated *out) noexcept
    {
        try {
            std::vector<Value> values;
            values.reserve(nargs);
            for (std::size_t i = 0; i < nargs; ++i) {
                auto v = from_hy(args[i]);
                if (!v) {
                    out->error = owned(v.error());
                    return;
                }
                values.push_back(std::move(*v));
            }
            Attrs attr_map;
            if (attrs && attrs->kind == HY_DICT)
                for (std::size_t i = 0; i < attrs->u.dict.len; ++i)
                    if (auto v = from_hy(attrs->u.dict.values[i]))
                        attr_map.insert_or_assign(std::string(view(attrs->u.dict.keys[i])),
                                                  std::move(*v));
            auto created = T::create(std::span<const Value>(values), attr_map);
            if (!created) {
                out->error = owned(created.error());
                return;
            }
            const std::string ports = ports_to_json(created->second);
            out->instance = new H{Host(host), std::move(created->first)};
            out->ports_json = owned(ports);
        } catch (...) {
            out->error = owned(what(std::current_exception()));
        }
    }

    static void on_start(void *inst) noexcept
    {
        auto *h = static_cast<H *>(inst);
        guarded(h, [h] { h->node.on_start(h->host); });
    }
    static void on_input(void *inst, std::uint32_t inlet, const HyValue *v) noexcept
    {
        auto *h = static_cast<H *>(inst);
        guarded(h, [h, inlet, v] {
            auto value = from_hy(*v);
            if (!value)
                h->host.error(value.error());
            else
                h->node.on_input(h->host, static_cast<std::size_t>(inlet), *value);
        });
    }
    static void on_timer(void *inst, std::uint64_t token) noexcept
    {
        auto *h = static_cast<H *>(inst);
        guarded(h, [h, token] { h->node.on_timer(h->host, token); });
    }
    static bool on_attr(void *inst, HyStr name, const HyValue *v) noexcept
    {
        auto *h = static_cast<H *>(inst);
        bool applied = false;
        guarded(h, [&] {
            if (auto value = from_hy(*v))
                applied = h->node.on_attr(h->host, view(name), *value);
        });
        return applied;
    }
    static void save_state(void *inst, void *sink, void (*put)(void *, const HyValue *)) noexcept
    {
        auto *h = static_cast<H *>(inst);
        guarded(h, [&] {
            if (std::optional<Value> state = h->node.save_state()) {
                ValueView view(*state);
                put(sink, view.get());
            }
        });
    }
    static void load_state(void *inst, const HyValue *v) noexcept
    {
        auto *h = static_cast<H *>(inst);
        guarded(h, [&] {
            if (auto value = from_hy(*v))
                h->node.load_state(h->host, *value);
        });
    }
    static void destroy(void *inst) noexcept
    {
        try {
            delete static_cast<H *>(inst);
        } catch (...) { // a throwing destructor ends here, not in the engine
        }
    }
};

template <class T>
HyNodeType node_type(const char *name, const char *category, const char *description,
                     const char *args)
{
    using A = Adapter<T>;
    HyNodeType t{};
    t.name = hy_str(name);
    t.category = hy_str(category);
    t.description = hy_str(description);
    t.args = hy_str(args);
    t.create = &A::create;
    t.on_input = &A::on_input;
    t.destroy = &A::destroy;
    if constexpr (requires(T &n, Host &h) { n.on_start(h); })
        t.on_start = &A::on_start;
    if constexpr (requires(T &n, Host &h, std::uint64_t k) { n.on_timer(h, k); })
        t.on_timer = &A::on_timer;
    if constexpr (requires(T &n, Host &h, std::string_view s, const Value &v) {
                      { n.on_attr(h, s, v) } -> std::convertible_to<bool>;
                  })
        t.on_attr = &A::on_attr;
    if constexpr (requires(T &n) {
                      { n.save_state() } -> std::convertible_to<std::optional<Value>>;
                  })
        t.save_state = &A::save_state;
    if constexpr (requires(T &n, Host &h, const Value &v) { n.load_state(h, v); })
        t.load_state = &A::load_state;
    return t;
}

} // namespace sdk
} // namespace hy::plugin

// One `(Type, "name", "category", "description", "args")` per node type.
#define HY_PLUGIN_PARENS_ ()
#define HY_PLUGIN_EXPAND_(...)                                                                     \
    HY_PLUGIN_EXPAND3_(HY_PLUGIN_EXPAND3_(HY_PLUGIN_EXPAND3_(__VA_ARGS__)))
#define HY_PLUGIN_EXPAND3_(...)                                                                    \
    HY_PLUGIN_EXPAND2_(HY_PLUGIN_EXPAND2_(HY_PLUGIN_EXPAND2_(__VA_ARGS__)))
#define HY_PLUGIN_EXPAND2_(...)                                                                    \
    HY_PLUGIN_EXPAND1_(HY_PLUGIN_EXPAND1_(HY_PLUGIN_EXPAND1_(__VA_ARGS__)))
#define HY_PLUGIN_EXPAND1_(...) __VA_ARGS__
#define HY_PLUGIN_FOR_EACH_(...)                                                                   \
    __VA_OPT__(HY_PLUGIN_EXPAND_(HY_PLUGIN_FOR_EACH_HELPER_(__VA_ARGS__)))
#define HY_PLUGIN_FOR_EACH_HELPER_(entry, ...)                                                     \
    HY_PLUGIN_ENTRY_ entry __VA_OPT__(, HY_PLUGIN_FOR_EACH_AGAIN_ HY_PLUGIN_PARENS_(__VA_ARGS__))
#define HY_PLUGIN_FOR_EACH_AGAIN_() HY_PLUGIN_FOR_EACH_HELPER_
#define HY_PLUGIN_ENTRY_(T, name, category, description, args)                                     \
    ::hy::plugin::sdk::node_type<T>(name, category, description, args)

#define HY_EXPORT_PLUGIN(NAME, VERSION, ...)                                                       \
    HY_PLUGIN_EXPORT std::uint32_t hy_plugin_abi_version(void)                                     \
    {                                                                                              \
        return HY_ABI_VERSION;                                                                     \
    }                                                                                              \
    HY_PLUGIN_EXPORT const HyPluginInfo *hy_plugin_describe(void)                                  \
    {                                                                                              \
        static const HyNodeType types[] = {HY_PLUGIN_FOR_EACH_(__VA_ARGS__)};                      \
        static const HyPluginInfo info{HY_ABI_VERSION,                                             \
                                       ::hy::plugin::hy_str(NAME),                                 \
                                       ::hy::plugin::hy_str(VERSION),                              \
                                       sizeof(types) / sizeof(types[0]),                           \
                                       types,                                                      \
                                       &::hy::plugin::sdk::free_str};                              \
        return &info;                                                                              \
    }
