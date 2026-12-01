#include "hy/engine/engine.hpp"

#include <algorithm>

namespace hy {
namespace {

/// Placeholder for a node whose type is unknown or failed to create: keeps args/attrs and ports.
class Stub final : public Node
{
public:
    void on_input(Ctx &, std::size_t, Value) override {}
};

Ports stub_ports(std::size_t inlets, std::size_t outlets)
{
    const auto spec = [](std::size_t i) {
        return PortSpec{std::to_string(i), PortType::Any, true, {}};
    };
    Ports p;
    for (std::size_t i = 0; i < inlets; ++i)
        p.inlets.push_back(spec(i));
    for (std::size_t i = 0; i < outlets; ++i)
        p.outlets.push_back(spec(i));
    return p;
}

std::string node_label(NodeId id)
{
    return "#" + std::to_string(id.v);
}

EngineError no_node(NodeId id)
{
    return {EngineError::Kind::NoNode, "no node " + node_label(id)};
}

EngineError from_graph(const GraphError &e)
{
    return {EngineError::Kind::Graph, e.message()};
}

} // namespace

Engine::Engine(Registry registry, ClockMode clock)
    : registry_(std::move(registry))
    , sched_(clock)
{}

Engine::~Engine()
{
    inbox_->close(); // senders get `false` from now on
    for (auto &[id, slot] : slots_)
        stop_slot(slot);
}

void Engine::stop_slot(Slot &slot)
{
    try {
        slot.node->on_stop();
    } catch (...) { // T7: a node must not take the engine down on the way out
    }
    for (const IoHandle &t : slot.tasks)
        t.cancel();
    slot.tasks.clear();
}

// ------------------------------------------------------------------------------- accessors

const Ports *Engine::ports(NodeId id) const
{
    const auto it = slots_.find(id);
    return it == slots_.end() ? nullptr : &it->second.ports;
}

std::optional<Policy> Engine::policy(NodeId id) const
{
    const auto it = slots_.find(id);
    return it == slots_.end() ? std::nullopt : std::optional(it->second.policy);
}

const std::string *Engine::node_error(NodeId id) const
{
    const auto it = slots_.find(id);
    return it == slots_.end() || !it->second.error ? nullptr : &*it->second.error;
}

const std::string *Engine::node_status(NodeId id) const
{
    const auto it = slots_.find(id);
    return it == slots_.end() || !it->second.status ? nullptr : &*it->second.status;
}

void Engine::log(std::string text)
{
    events_.push_back(EngineEvent::log(std::nullopt, std::move(text)));
}

std::vector<EngineEvent> Engine::drain_events()
{
    return propagate(std::exchange(events_, {}));
}

// -------------------------------------------------------------------------------- building

Instance Engine::stub_for(NodeId id) const
{
    std::size_t ins = 0, outs = 0;
    std::vector<Connection> all = patch_.graph.connections();
    for (const auto &[owner, conns] : hidden_.conns)
        all.insert(all.end(), conns.begin(), conns.end());
    for (const Connection &c : all) {
        if (c.to.node == id)
            ins = std::max<std::size_t>(ins, c.to.port + 1u);
        if (c.from.node == id)
            outs = std::max<std::size_t>(outs, c.from.port + 1u);
    }
    return Instance::make<Stub>(stub_ports(ins, outs)).with_policy(Policy::Any);
}

std::optional<std::string> Engine::install(const NodeDef &def)
{
    std::optional<Instance> instance;
    std::optional<std::string> problem;
    auto created = subpatch_instance(def);
    if (!created) {
        if (const auto factory = registry_.get(def.ty))
            created = factory->create(def.args, def.attrs);
        else
            problem = "unknown node type `" + def.ty + "`";
    }
    if (created) {
        if (*created)
            instance = std::move(**created);
        else
            problem = "cannot create `" + def.text() + "`: " + created->error();
    }
    if (!instance)
        instance = stub_for(def.id);

    Policy policy = instance->policy;
    if (const auto it = def.attrs.find("policy"); it != def.attrs.end()) {
        const Symbol *s = it->second.get_if<Symbol>();
        if (const auto p = s ? parse_policy(s->view()) : std::nullopt)
            policy = *p;
        else
            problem = "invalid @policy `" + to_string(it->second) + "`";
    }
    const std::optional<Subpatch> subpatch = instance->subpatch;
    install_instance(def.id, std::move(*instance), policy, problem);
    if (subpatch) {
        if (auto inner = expand(def, *subpatch)) {
            problem = problem ? *problem + "; " + *inner : *inner;
            set_error(def.id, *problem); // shown on the node, like any creation problem
        }
    } else {
        drop_children(def.id);
    }
    return problem;
}

void Engine::install_instance(NodeId id, Instance instance, Policy policy,
                              std::optional<std::string> error)
{
    ++next_generation_;
    if (instance.widget)
        ui_dirty_.insert(id);
    Slot slot;
    slot.widget = std::move(instance.widget);
    slot.inputs = Inputs(instance.ports.inlets.size());
    slot.ports = std::move(instance.ports);
    slot.node = std::move(instance.node);
    slot.policy = policy;
    slot.generation = next_generation_;
    slot.error = error;
    if (error)
        events_.push_back(EngineEvent::node_error(id, *error));
    const bool had_error = slot.error.has_value();

    const auto old = slots_.find(id);
    if (old == slots_.end()) {
        slots_.emplace(id, std::move(slot));
        return;
    }
    Slot previous = std::move(old->second);
    old->second = std::move(slot);
    unlisten_all(id);
    if (previous.error && !had_error)
        events_.push_back(EngineEvent::node_ok(id));
    stop_slot(previous);
}

void Engine::unlisten_all(NodeId id)
{
    std::erase_if(buses_, [id](auto &kv) {
        kv.second.erase(id);
        return kv.second.empty();
    });
}

void Engine::rebuild_routes()
{
    routes_.clear();
    std::vector<Connection> conns = patch_.graph.sorted_connections();
    for (const auto &[owner, hidden] : hidden_.conns)
        conns.insert(conns.end(), hidden.begin(), hidden.end());
    std::ranges::stable_sort(conns, [](const Connection &a, const Connection &b) {
        return std::tie(a.from, a.order, a.to) < std::tie(b.from, b.order, b.to);
    });
    for (const Connection &c : conns)
        for (const PortRef &from :
             emission_ports(c.from)) // what leaves a proxy starts at the outlet inside
            routes_[from].push_back(c.to);
}

void Engine::rebuild_outlet(PortRef from)
{
    const auto src = slots_.find(from.node);
    if (src != slots_.end() && src->second.proxy) {
        rebuild_routes(); // a proxy's connections start at its `outlet` nodes inside
        return;
    }
    std::vector<PortRef> targets;
    for (const Connection &c : patch_.graph.outgoing(from))
        targets.push_back(c.to);
    if (targets.empty())
        routes_.erase(from);
    else
        routes_[from] = std::move(targets);
}

void Engine::start_nodes(std::span<const NodeId> ids)
{
    // Every on_start runs first, then the outputs are delivered: no node gets data before it has
    // started (`metro @autostart` on load).
    std::vector<NodeId> all;
    std::unordered_map<NodeId, bool> seen;
    const auto add = [&](NodeId id) {
        if (seen.emplace(id, true).second)
            all.push_back(id);
    };
    for (const NodeId id : ids)
        add(id);
    for (const NodeId id : std::exchange(pending_start_, {}))
        add(id);
    std::vector<std::pair<NodeId, std::vector<Emit>>> started;
    for (const NodeId id : all)
        started.emplace_back(id, invoke(id, [](Node &n, Ctx &ctx) { n.on_start(ctx); }));
    for (auto &[id, emits] : started)
        cascade(id, std::move(emits));
}

std::vector<std::string> Engine::drop_invalid_connections()
{
    std::vector<std::string> problems;
    std::vector<Connection> invalid;
    for (const Connection &c : patch_.graph.connections())
        if (!check_ports(c.from, c.to))
            invalid.push_back(c);
    for (const Connection &c : invalid) {
        (void)patch_.graph.disconnect(c.from, c.to);
        problems.push_back("dropped connection " + node_label(c.from.node) + ":" +
                           std::to_string(c.from.port) + " \xe2\x86\x92 " + node_label(c.to.node) +
                           ":" + std::to_string(c.to.port) + " (no such port)");
    }
    return problems;
}

LoadReport Engine::load(Patch patch)
{
    for (auto &[id, slot] : slots_)
        stop_slot(slot);
    slots_.clear();
    buses_.clear();
    vars_.clear();
    hidden_ = Hidden{};
    pending_start_.clear();
    patch_ = std::move(patch);

    LoadReport report;
    std::vector<NodeDef> defs;
    for (const auto &[id, def] : patch_.graph.nodes())
        defs.push_back(def);
    for (const NodeDef &def : defs)
        if (auto problem = install(def))
            report.problems.push_back(node_label(def.id) + ": " + *problem);
    for (std::string &p : drop_invalid_connections())
        report.problems.push_back(std::move(p));
    rebuild_routes();
    std::vector<NodeId> ids;
    for (const NodeDef &def : defs)
        ids.push_back(def.id);
    start_nodes(ids);
    return report;
}

std::vector<Connection> Engine::recreate(NodeId id)
{
    const NodeDef *cur = patch_.graph.node(id);
    if (!cur)
        return {};
    const NodeDef def = *cur;
    install(def);
    auto dropped = patch_.graph.retain_connections([this](const Connection &c) {
        const auto from = slots_.find(c.from.node);
        const auto to = slots_.find(c.to.node);
        return from != slots_.end() && c.from.port < from->second.ports.outlets.size() &&
               to != slots_.end() && c.to.port < to->second.ports.inlets.size();
    });
    rebuild_routes();
    start_nodes(std::array{id});
    return dropped;
}

std::expected<std::vector<Connection>, EngineError> Engine::set_args(NodeId id,
                                                                     std::vector<Value> args)
{
    NodeDef *def = patch_.graph.node_mut(id);
    if (!def)
        return std::unexpected(no_node(id));
    def->args = std::move(args);
    return recreate(id);
}

std::expected<std::vector<Connection>, EngineError>
Engine::set_attr(NodeId id, std::string_view name, Value value)
{
    NodeDef *def = patch_.graph.node_mut(id);
    if (!def)
        return std::unexpected(no_node(id));
    def->attrs.insert_or_assign(std::string(name), value);
    if (name == "policy") {
        const Symbol *s = value.get_if<Symbol>();
        const auto p = s ? parse_policy(s->view()) : std::nullopt;
        const auto slot = slots_.find(id);
        if (p && slot != slots_.end())
            slot->second.policy = *p;
        else
            set_error(id, "invalid @policy `" + to_string(value) + "`");
        return std::vector<Connection>{};
    }
    bool handled = false;
    auto emits = invoke(id, [&](Node &n, Ctx &ctx) { handled = n.on_attr(ctx, name, value); });
    cascade(id, std::move(emits));
    if (handled)
        return std::vector<Connection>{};
    return recreate(id);
}

std::expected<void, EngineError> Engine::move_node(NodeId id, std::array<float, 2> pos)
{
    NodeDef *def = patch_.graph.node_mut(id);
    if (!def)
        return std::unexpected(no_node(id));
    def->pos = pos;
    return {};
}

bool Engine::apply_attrs(NodeId id, const Attrs &old_attrs, const Attrs &new_attrs)
{
    // An attribute that disappeared: recreate with the defaults (`size` is presentation only).
    for (const auto &[k, v] : old_attrs)
        if (!new_attrs.contains(k) && k != "size")
            return false;
    for (const auto &[name, value] : new_attrs) {
        const auto old = old_attrs.find(name);
        if ((old != old_attrs.end() && old->second == value) || name == "size")
            continue;
        if (name == "policy") {
            const Symbol *s = value.get_if<Symbol>();
            const auto p = s ? parse_policy(s->view()) : std::nullopt;
            const auto slot = slots_.find(id);
            if (!p || slot == slots_.end())
                return false;
            slot->second.policy = *p;
            continue;
        }
        bool handled = false;
        auto emits = invoke(id, [&](Node &n, Ctx &ctx) { handled = n.on_attr(ctx, name, value); });
        cascade(id, std::move(emits));
        if (!handled)
            return false;
    }
    return true;
}

std::vector<std::string> Engine::apply_graph(const Graph &target)
{
    std::vector<std::string> problems;
    std::vector<NodeId> current;
    for (const auto &[id, def] : patch_.graph.nodes())
        current.push_back(id);
    for (const NodeId id : current)
        if (!target.node(id))
            (void)remove_node(id);

    std::vector<NodeId> to_start;
    struct AttrChange
    {
        NodeId id;
        Attrs old_attrs, new_attrs;
    };
    std::vector<AttrChange> attr_changes;
    for (const auto &[id, def] : target.nodes()) {
        NodeDef *cur = patch_.graph.node_mut(id);
        if (!cur) {
            (void)patch_.graph.insert_node(def);
            to_start.push_back(id);
            continue;
        }
        const bool same_sub = cur->sub == def.sub || (cur->sub && def.sub && *cur->sub == *def.sub);
        const bool recreate_it = cur->ty != def.ty || cur->args != def.args || !same_sub;
        const bool attrs_changed = cur->attrs != def.attrs;
        Attrs old_attrs = std::move(cur->attrs);
        *cur = def;
        if (recreate_it)
            to_start.push_back(id);
        else if (attrs_changed)
            attr_changes.push_back({id, std::move(old_attrs), def.attrs});
    }
    // Connections first, so that stubs can infer their ports from them.
    patch_.graph.retain_connections([&target](const Connection &c) {
        return std::ranges::any_of(target.connections(), [&c](const Connection &t) {
            return t.from == c.from && t.to == c.to;
        });
    });
    for (const Connection &c : target.connections())
        if (!patch_.graph.set_order(c.from, c.to, c.order))
            (void)patch_.graph.insert_connection(c);

    for (const NodeId id : to_start)
        if (const NodeDef *cur = patch_.graph.node(id)) {
            const NodeDef def = *cur;
            if (auto p = install(def))
                problems.push_back(node_label(id) + ": " + *p);
        }
    for (std::string &p : drop_invalid_connections())
        problems.push_back(std::move(p));
    rebuild_routes();
    for (AttrChange &ch : attr_changes) {
        if (!apply_attrs(ch.id, ch.old_attrs, ch.new_attrs)) {
            if (const NodeDef *cur = patch_.graph.node(ch.id)) {
                const NodeDef def = *cur;
                if (auto p = install(def))
                    problems.push_back(node_label(ch.id) + ": " + *p);
            }
            to_start.push_back(ch.id);
        }
    }
    start_nodes(to_start);
    return problems;
}

void Engine::set_meta(PatchMeta meta, std::optional<PanelSettings> panel)
{
    patch_.meta = std::move(meta);
    patch_.panel = panel;
}

const std::string *Engine::widget(NodeId id) const
{
    const auto it = slots_.find(id);
    return it == slots_.end() || !it->second.widget ? nullptr : &*it->second.widget;
}

void Engine::ui_input(NodeId id, Value value)
{
    auto emits = invoke(id, [&](Node &n, Ctx &ctx) { n.on_ui(ctx, std::move(value)); });
    cascade(id, std::move(emits));
}

std::optional<Value> Engine::ui_state(NodeId id)
{
    const auto it = slots_.find(id);
    if (it == slots_.end())
        return std::nullopt;
    try {
        return it->second.node->ui_state();
    } catch (const std::exception &e) { // T7
        set_error(id, e.what());
    } catch (...) {
        set_error(id, "unknown exception");
    }
    return std::nullopt;
}

std::vector<std::pair<NodeId, Value>> Engine::take_ui_updates()
{
    std::vector<std::pair<NodeId, Value>> out;
    for (const NodeId id : std::exchange(ui_dirty_, {}))
        if (auto v = ui_state(id))
            out.emplace_back(id, std::move(*v));
    return out;
}

std::vector<std::pair<NodeId, Value>> Engine::all_ui_states()
{
    std::vector<NodeId> ids;
    for (const auto &[id, slot] : slots_)
        if (slot.widget)
            ids.push_back(id);
    std::ranges::sort(ids);
    std::vector<std::pair<NodeId, Value>> out;
    for (const NodeId id : ids)
        if (auto v = ui_state(id))
            out.emplace_back(id, std::move(*v));
    return out;
}

NodeId Engine::add_node(NodeDef def)
{
    const NodeId id = patch_.graph.add_node(std::move(def));
    const NodeDef copy = *patch_.graph.node(id);
    install(copy);
    start_nodes(std::array{id});
    return id;
}

std::expected<NodeId, EngineError> Engine::add_node_text(std::string_view text,
                                                         std::array<float, 2> pos)
{
    auto b = parse_box(text);
    if (!b)
        return std::unexpected(EngineError{EngineError::Kind::Text, b.error().message()});
    NodeDef def(b->ty, std::move(b->args));
    def.attrs = std::move(b->attrs);
    def.pos = pos;
    return add_node(std::move(def));
}

NodeId Engine::add_instance(NodeDef def, Instance instance)
{
    const NodeId id = patch_.graph.add_node(std::move(def));
    const Policy policy = instance.policy;
    install_instance(id, std::move(instance), policy, std::nullopt);
    start_nodes(std::array{id});
    return id;
}

bool Engine::replace_instance(NodeId id, Instance instance)
{
    if (!slots_.contains(id))
        return false;
    const Policy policy = instance.policy;
    install_instance(id, std::move(instance), policy, std::nullopt);
    start_nodes(std::array{id});
    return true;
}

std::expected<NodeDef, EngineError> Engine::remove_node(NodeId id)
{
    auto def = patch_.graph.remove_node(id);
    if (!def)
        return std::unexpected(from_graph(def.error()));
    drop_children(id);
    forget(id);
    if (const auto it = slots_.find(id); it != slots_.end()) {
        Slot slot = std::move(it->second);
        slots_.erase(it);
        unlisten_all(id);
        stop_slot(slot);
    }
    ui_dirty_.erase(id);
    rebuild_routes();
    return std::move(*def);
}

std::expected<void, EngineError> Engine::check_ports(PortRef from, PortRef to) const
{
    const auto src = slots_.find(from.node);
    if (src == slots_.end())
        return std::unexpected(no_node(from.node));
    const auto dst = slots_.find(to.node);
    if (dst == slots_.end())
        return std::unexpected(no_node(to.node));
    if (from.port >= src->second.ports.outlets.size())
        return std::unexpected(EngineError{EngineError::Kind::NoOutlet,
                                           "node " + node_label(from.node) + " has no outlet " +
                                               std::to_string(from.port)});
    if (to.port >= dst->second.ports.inlets.size())
        return std::unexpected(EngineError{EngineError::Kind::NoInlet,
                                           "node " + node_label(to.node) + " has no inlet " +
                                               std::to_string(to.port)});
    return {};
}

std::expected<void, EngineError> Engine::connect(PortRef from, PortRef to)
{
    if (auto r = check_ports(from, to); !r)
        return r;
    if (auto r = patch_.graph.connect(from, to); !r)
        return std::unexpected(from_graph(r.error()));
    rebuild_outlet(from);
    return {};
}

std::expected<void, EngineError> Engine::disconnect(PortRef from, PortRef to)
{
    if (auto r = patch_.graph.disconnect(from, to); !r)
        return std::unexpected(from_graph(r.error()));
    rebuild_outlet(from);
    return {};
}

std::expected<void, EngineError> Engine::reorder(PortRef from, PortRef to, std::size_t index)
{
    if (auto r = patch_.graph.reorder(from, to, index); !r)
        return std::unexpected(from_graph(r.error()));
    rebuild_outlet(from);
    return {};
}

// ------------------------------------------------------------------------------------ taps

TapId Engine::tap(PortRef outlet)
{
    const TapId id{++next_tap_};
    for (const PortRef &port : emission_ports(outlet))
        taps_[port].push_back(id);
    return id;
}

void Engine::untap(TapId id)
{
    std::erase_if(taps_, [id](auto &kv) {
        std::erase(kv.second, id);
        return kv.second.empty();
    });
    tap_values_.erase(id);
}

std::vector<std::pair<TapId, Value>> Engine::take_tap_values()
{
    std::vector<std::pair<TapId, Value>> v;
    v.reserve(tap_values_.size());
    for (auto &kv : tap_values_)
        v.emplace_back(kv.first, std::move(kv.second));
    tap_values_.clear();
    return v;
}

// -------------------------------------------------------------------------------- execution

void Engine::set_error(NodeId id, std::string message)
{
    const auto it = slots_.find(id);
    if (it == slots_.end() || it->second.error == message)
        return;
    it->second.error = message;
    events_.push_back(EngineEvent::node_error(id, std::move(message)));
}

std::vector<Emit> Engine::invoke(NodeId id, const std::function<void(Node &, Ctx &)> &f)
{
    std::vector<Emit> out;
    const auto it = slots_.find(id);
    if (it == slots_.end())
        return out;
    Slot &slot = it->second;
    Ctx ctx(CtxParts{id, slot.generation, slot.inputs, slot.ports, slot.policy, out, sched_,
                     events_, slot.error, slot.status, ui_dirty_, buses_, vars_, &io_,
                     &slot.tasks});
    guarded_call(ctx, [&] { f(*slot.node, ctx); }); // T7
    return out;
}

void Engine::push_emits(NodeId from, std::vector<Emit> emits, std::vector<Delivery> &stack)
{
    const std::size_t base = stack.size();
    const auto src = slots_.find(from);
    const std::size_t n_out = src == slots_.end() ? 0 : src->second.ports.outlets.size();
    for (Emit &e : emits) {
        if (e.kind == Emit::Kind::Out) {
            if (e.outlet >= n_out) {
                set_error(from, "internal: emit to nonexistent outlet " + std::to_string(e.outlet));
                continue;
            }
            const PortRef port{from,
                               static_cast<std::uint16_t>(std::min<std::size_t>(e.outlet, 0xFFFF))};
            if (!taps_.empty()) {
                if (const auto t = taps_.find(port); t != taps_.end())
                    for (const TapId id : t->second)
                        tap_values_.insert_or_assign(id, e.value);
            }
            if (const auto r = routes_.find(port); r != routes_.end())
                for (const PortRef &target : r->second)
                    stack.emplace_back(PortDelivery{target, e.value});
        } else if (const auto b = buses_.find(e.bus); b != buses_.end()) {
            for (const NodeId node : b->second)
                stack.emplace_back(BusDelivery{node, e.bus, e.value});
        }
    }
    // The first emitted, first connected goes on top.
    std::reverse(stack.begin() + static_cast<std::ptrdiff_t>(base), stack.end());
}

std::vector<Emit> Engine::deliver(PortRef to, Value value)
{
    const auto it = slots_.find(to.node);
    if (it == slots_.end())
        return {}; // removed while the cascade ran: skipped silently
    const std::size_t inlet = to.port;
    if (inlet >= it->second.ports.inlets.size()) {
        set_error(to.node, "no inlet " + std::to_string(inlet));
        return {};
    }
    const PortSpec spec = it->second.ports.inlets[inlet];
    auto coerced = coerce(spec.ty, std::move(value));
    if (!coerced) {
        set_error(to.node, "inlet " + std::to_string(inlet) + " `" + spec.name + "` expects " +
                               std::string(port_type_name(coerced.error().expected)) + ", got " +
                               std::string(coerced.error().value.type_name()));
        return {};
    }
    return invoke(to.node, [&](Node &n, Ctx &ctx) { n.on_input(ctx, inlet, std::move(*coerced)); });
}

void Engine::cascade(NodeId origin, std::vector<Emit> emits)
{
    std::vector<Delivery> stack = std::exchange(stack_, {});
    stack.clear();
    push_emits(origin, std::move(emits), stack);
    run_stack(std::move(stack));
}

void Engine::cascade_from(PortRef to, Value value)
{
    std::vector<Delivery> stack = std::exchange(stack_, {});
    stack.clear();
    stack.emplace_back(PortDelivery{to, std::move(value)});
    run_stack(std::move(stack));
}

void Engine::run_stack(std::vector<Delivery> stack)
{
    ++metrics_.cascades;
    std::uint64_t deliveries = 0;
    while (!stack.empty()) {
        Delivery d = std::move(stack.back());
        stack.pop_back();
        ++deliveries;
        if (deliveries > limits_.max_deliveries || stack.size() >= limits_.max_stack) {
            ++metrics_.aborted_cascades;
            const NodeId node = std::visit(
                [](const auto &x) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(x)>, PortDelivery>)
                        return x.to.node;
                    else
                        return x.node;
                },
                d);
            set_error(node, "cascade aborted after " + std::to_string(deliveries) +
                                " deliveries (stack " + std::to_string(stack.size()) +
                                "): feedback loop?");
            stack.clear();
            break;
        }
        if (const auto *pd = std::get_if<PortDelivery>(&d)) {
            if (auto targets = redirect(pd->to)) {
                // an inlet of a subpatch: on to the `inlet` nodes inside (first copy first)
                for (auto it = targets->rbegin(); it != targets->rend(); ++it)
                    stack.emplace_back(PortDelivery{*it, pd->value});
                continue;
            }
        }
        NodeId node;
        std::vector<Emit> emits;
        if (auto *p = std::get_if<PortDelivery>(&d)) {
            node = p->to.node;
            emits = deliver(p->to, std::move(p->value));
        } else {
            auto &b = std::get<BusDelivery>(d);
            node = b.node;
            emits = invoke(node,
                           [&](Node &n, Ctx &ctx) { n.on_named(ctx, b.name, std::move(b.value)); });
        }
        push_emits(node, std::move(emits), stack);
        metrics_.max_stack = std::max(metrics_.max_stack, stack.size());
    }
    metrics_.deliveries += deliveries;
    stack_ = std::move(stack);
}

void Engine::send(PortRef to, Value value)
{
    cascade_from(to, std::move(value));
}

void Engine::send_at(Time at, PortRef to, Value value)
{
    sched_.deliver(at, to, std::move(value));
}

void Engine::dispatch(Entry entry)
{
    if (auto *t = std::get_if<TimerEvent>(&entry.event)) {
        const auto it = slots_.find(t->node);
        if (it != slots_.end() && it->second.generation == t->generation) {
            const std::uint64_t token = t->token;
            auto emits = invoke(t->node, [token](Node &n, Ctx &ctx) { n.on_timer(ctx, token); });
            cascade(t->node, std::move(emits));
        }
    } else {
        auto &d = std::get<DeliverEvent>(entry.event);
        cascade_from(d.to, std::move(d.value));
    }
}

void Engine::handle_inbox(InboxMsg msg)
{
    if (auto *a = std::get_if<AsyncInbox>(&msg)) {
        const auto it = slots_.find(a->node);
        if (it == slots_.end() || it->second.generation != a->generation)
            return; // the node is gone or was recreated: the late message is dropped
        auto emits =
            invoke(a->node, [&](Node &n, Ctx &ctx) { n.on_async(ctx, std::move(a->msg)); });
        cascade(a->node, std::move(emits));
    } else if (auto *s = std::get_if<SendInbox>(&msg)) {
        cascade_from(s->to, std::move(s->value));
    } else {
        std::get<CallInbox>(msg).fn(*this);
    }
}

void Engine::drain_inbox()
{
    InboxMsg msg;
    while (inbox_->try_pop(msg)) {
        sched_.note_external();
        handle_inbox(std::move(msg));
    }
}

bool Engine::wait_message(std::chrono::nanoseconds timeout)
{
    InboxMsg msg;
    if (!inbox_->wait_pop(timeout, msg))
        return false;
    sched_.note_external();
    handle_inbox(std::move(msg));
    return true;
}

void Engine::flush_events()
{
    if (on_events_)
        on_events_(drain_events());
}

void Engine::run_until(Time t)
{
    hy::run_until(sched_, *this, t);
}

void Engine::advance(std::chrono::nanoseconds d)
{
    hy::advance(sched_, *this, d);
}

void Engine::run_realtime(const std::atomic<bool> &stop,
                          std::function<void(std::vector<EngineEvent>)> on_events)
{
    on_events_ = std::move(on_events);
    hy::run_realtime(sched_, *this, stop, metrics_.lateness, limits_.run);
    on_events_ = nullptr;
}

} // namespace hy
