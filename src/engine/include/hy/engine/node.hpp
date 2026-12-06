// The node API: Node, Instance, NodeFactory, Registry (03-engine §1, §3).
#pragma once

#include <concepts>
#include <cstddef>
#include <exception>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "hy/core/graph.hpp"
#include "hy/core/ports.hpp"
#include "hy/engine/async.hpp"
#include "hy/engine/ctx.hpp"

namespace hy {

/// X-41: the change of a widget whose state is series of (x, y) points that grow at the end (a
/// strip chart), for clients that take changes instead of the whole state.
struct SeriesFrame
{
    /// The series replace what a client holds (thinned like ui_state); else they are appended.
    bool reset = false;
    /// After that a client drops the points with x < keep_from.
    double keep_from = 0;
    struct Points
    {
        std::vector<double> x, y;
    };
    std::vector<Points> series;
};

/// A node instance; lives on the scheduler thread. Callbacks must not block or do IO (ADR-0002) and
/// report errors through Ctx::error. An exception that escapes a callback is caught by the engine
/// (guarded_call) and becomes the node's error with the text of what().
///
/// By default every input is stored in its inlet slot and the policy decides whether `fire` runs.
class Node
{
public:
    Node() = default;
    Node(const Node &) = delete;
    Node &operator=(const Node &) = delete;
    virtual ~Node() = default;

    /// After creation and connection (also after a patch load).
    virtual void on_start(Ctx &) {}
    /// A value arrived on `inlet`, already coerced to the inlet type. Override for control
    /// messages that bypass the policy.
    virtual void on_input(Ctx &ctx, std::size_t inlet, Value v)
    {
        if (ctx.accept(inlet, std::move(v)))
            fire(ctx, inlet);
    }
    /// The policy says: compute. `inlet` is the one that triggered it.
    virtual void fire(Ctx &, std::size_t /*inlet*/) {}
    virtual void on_timer(Ctx &, std::uint64_t /*token*/) {}
    /// A message from an IoTask or a thread (NodeSender).
    virtual void on_async(Ctx &, AsyncMsg) {}
    /// A value sent on a bus this node listens on.
    virtual void on_named(Ctx &, std::string_view /*bus*/, Value) {}
    /// An attribute changed: true = applied in place, false = the node is recreated.
    virtual bool on_attr(Ctx &, std::string_view /*name*/, const Value &) { return false; }
    /// Before the node is destroyed (removed, recreated, engine shutdown).
    virtual void on_stop() {}
    /// State that should survive a recreation of the node with the same type (new arguments, an
    /// attribute that on_attr did not apply, a reloaded plugin): taken from the old instance before
    /// its on_stop and handed to the new one in load_state, just before its on_start (X-29). Not
    /// written to the patch file.
    virtual std::optional<Value> save_state() { return std::nullopt; }
    virtual void load_state(Ctx &, Value) {}
    /// The user operated this node's widget.
    virtual void on_ui(Ctx &, Value) {}
    /// Widget state for clients; called outside callbacks, after Ctx::ui_changed, at most once per
    /// client frame.
    virtual std::optional<Value> ui_state() { return std::nullopt; }
    /// X-41: what changed since the last call, for a widget whose state is series that grow at
    /// the end (nullopt: the node has no such state, clients get ui_state). Called like
    /// ui_state, once per frame after Ctx::ui_changed, for every client at once.
    virtual std::optional<SeriesFrame> ui_series() { return std::nullopt; }
    /// All the data the widget holds, not thinned for the screen (a chart's series, for a CSV
    /// file; X-37). Called outside callbacks.
    virtual std::optional<Value> export_data() { return std::nullopt; }
};

/// The node of a subpatch: it has the graph's ports and does nothing itself.
class Proxy final : public Node
{};

/// A graph that runs inside a node: an abstraction, a subpatch (`p`) or the copies of `clone`
/// (03 §10, ADR-0009). The node never runs; the engine installs the graph as hidden nodes.
struct Subpatch
{
    std::shared_ptr<const Graph> graph;
    std::size_t copies = 1; // `#i` is the index of the copy
    bool select = false;    // the first inlet is a `target` choosing the copy the others reach
};

/// A created node: the instance, its ports and default policy.
struct Instance
{
    std::unique_ptr<Node> node;
    Ports ports;
    Policy policy = Policy::HotCold;
    std::optional<std::string> widget; // "slider", "chart"…: the widget clients draw
    std::optional<Subpatch> subpatch;  // a graph that runs inside this node
    /// Takes on_ui() and has a ui_state() without being drawn as a widget (a device whose own
    /// window in the editor talks to it: `esp32`'s firmware designer).
    bool ui = false;

    Instance() = default;
    Instance(std::unique_ptr<Node> n, Ports p)
        : node(std::move(n))
        , ports(std::move(p))
    {}
    /// Constructs the node in place: `Instance::make<Twice>(ports, 2.0)`.
    template <class N, class... Args>
        requires std::derived_from<N, Node> && std::constructible_from<N, Args...>
    static Instance make(Ports p, Args &&...args)
    {
        return Instance(std::make_unique<N>(std::forward<Args>(args)...), std::move(p));
    }

    Instance with_subpatch(this Instance self, Subpatch s)
    {
        self.subpatch = std::move(s);
        return self;
    }
    Instance with_widget(this Instance self, std::string_view kind)
    {
        self.widget = std::string(kind);
        return self;
    }
    Instance with_ui(this Instance self)
    {
        self.ui = true;
        return self;
    }
    Instance with_policy(this Instance self, Policy p)
    {
        self.policy = p;
        return self;
    }
};

/// Creates nodes of one type.
class NodeFactory
{
public:
    virtual ~NodeFactory() = default;
    virtual const NodeDoc &doc() const = 0;
    virtual std::expected<Instance, std::string> create(std::span<const Value> args,
                                                        const Attrs &attrs) const = 0;
};

using CreateFn =
    std::function<std::expected<Instance, std::string>(std::span<const Value>, const Attrs &)>;

/// A factory from a function.
class FnFactory final : public NodeFactory
{
public:
    FnFactory(NodeDoc doc, CreateFn create)
        : doc_(std::move(doc))
        , create_(std::move(create))
    {}
    const NodeDoc &doc() const override { return doc_; }
    std::expected<Instance, std::string> create(std::span<const Value> args,
                                                const Attrs &attrs) const override
    {
        return create_(args, attrs);
    }

private:
    NodeDoc doc_;
    CreateFn create_;
};

/// Node types known to the engine, by name and alias. A type name is any string (`+`,
/// `array.fft`, `lib/abs`, `__probe`); names starting with `__` are internal and hidden from
/// clients (by the hub, not here). Scheduler thread only.
class Registry
{
public:
    /// Under the name and every alias; a later registration overrides an earlier one.
    void register_factory(std::shared_ptr<const NodeFactory> factory);
    /// register_factory(FnFactory(doc, create)).
    void add(NodeDoc doc, CreateFn create);
    /// By name or alias; null if unknown.
    std::shared_ptr<const NodeFactory> get(std::string_view name) const;
    /// The factory registered under `name` and all its other names.
    void remove(std::string_view name);
    /// Every type once, sorted by name.
    std::vector<const NodeDoc *> docs() const;
    /// Every name and alias, sorted (autocompletion).
    std::vector<std::string_view> names() const;

    /// What a parameter of a type can be, listed when a client asks (the ports and devices present
    /// now). `param`: "0" for the first argument, "@source" for an attribute. Called on the
    /// scheduler thread: it must be quick.
    using ChoicesFn = std::function<std::vector<Choice>()>;
    void add_choices(std::string type, std::string param, ChoicesFn list);
    /// The choices of every parameter of `type` (by name or alias) that has them.
    std::vector<ParamChoices> choices(std::string_view type) const;

private:
    std::map<std::string, std::shared_ptr<const NodeFactory>, std::less<>> by_name_;
    std::map<std::string, std::vector<std::pair<std::string, ChoicesFn>>, std::less<>> choices_;
};

/// Calls `f()`; an exception becomes the node's error (T7) and the engine keeps running. Returns
/// whether `f` completed normally.
template <class F>
bool guarded_call(Ctx &ctx, F &&f) noexcept
{
    try {
        std::forward<F>(f)();
        return true;
    } catch (const std::exception &e) {
        ctx.error(e.what());
    } catch (...) {
        ctx.error("unknown exception");
    }
    return false;
}

} // namespace hy
