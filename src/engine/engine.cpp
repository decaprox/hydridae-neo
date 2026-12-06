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

template <class F>
void Engine::invoke_into(NodeId id, Slot &slot, std::vector<Emit> &out, F &&f)
{
    Ctx ctx(CtxParts{id, slot.generation, slot.inputs, slot.ports, slot.policy, out, sched_,
                     events_, slot.error, slot.status, ui_dirty_, buses_, vars_, &io_,
                     &slot.tasks});
    guarded_call(ctx, [&] { std::forward<F>(f)(*slot.node, ctx); }); // T7
}

template <class F>
std::vector<Emit> Engine::invoke(NodeId id, F &&f)
{
    std::vector<Emit> out;
    if (Slot *slot = slots_.find(id))
        invoke_into(id, *slot, out, std::forward<F>(f));
    return out;
}

Engine::Engine(Registry registry, ClockMode clock)
    : registry_(std::move(registry))
    , sched_(clock)
{}

Engine::~Engine()
{
    inbox_->close(); // senders get `false` from now on
    slots_.for_each([this](NodeId, Slot &slot) { stop_slot(slot); });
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
    const Slot *s = slots_.find(id);
    return s ? &s->ports : nullptr;
}

std::optional<Policy> Engine::policy(NodeId id) const
{
    const Slot *s = slots_.find(id);
    return s ? std::optional(s->policy) : std::nullopt;
}

const std::string *Engine::node_error(NodeId id) const
{
    const Slot *s = slots_.find(id);
    return s && s->error ? &*s->error : nullptr;
}

const std::string *Engine::node_status(NodeId id) const
{
    const Slot *s = slots_.find(id);
    return s && s->status ? &*s->status : nullptr;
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
    // A stub carries no state, and a stub's replacement gets none (`type` empty when the type is
    // unknown or creation failed).
    install_instance(def.id, std::move(*instance), policy, problem, problem ? "" : def.ty);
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
                              std::optional<std::string> error, std::string_view type)
{
    ++next_generation_;
    if (instance.widget || instance.ui)
        ui_dirty_.insert(id);
    Slot slot;
    slot.widget = std::move(instance.widget);
    slot.ui = instance.ui;
    slot.inputs = Inputs(instance.ports.inlets.size());
    slot.ports = std::move(instance.ports);
    slot.node = std::move(instance.node);
    slot.policy = policy;
    slot.generation = next_generation_;
    slot.error = error;
    slot.type = std::string(type);
    if (error)
        events_.push_back(EngineEvent::node_error(id, *error));
    const bool had_error = slot.error.has_value();

    Slot *old = slots_.find(id);
    if (!old) {
        slots_.put(id, std::move(slot));
        return;
    }
    slot.routes = std::move(old->routes); // the connections stay, only the instance changes
    if (!type.empty() && old->type == type && old->node) {
        try { // T7: a node must not take the engine down
            slot.carried_state = old->node->save_state();
        } catch (...) {
        }
    }
    Slot previous = std::move(*old);
    *old = std::move(slot);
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
    slots_.for_each([](NodeId, Slot &slot) { slot.routes.clear(); });
    std::vector<Connection> conns = patch_.graph.sorted_connections();
    for (const auto &[owner, hidden] : hidden_.conns)
        conns.insert(conns.end(), hidden.begin(), hidden.end());
    std::ranges::stable_sort(conns, [](const Connection &a, const Connection &b) {
        return std::tie(a.from, a.order, a.to) < std::tie(b.from, b.order, b.to);
    });
    for (const Connection &c : conns)
        for (const PortRef &from :
             emission_ports(c.from)) // what leaves a proxy starts at the outlet inside
            if (Slot *src = slots_.find(from.node)) {
                if (src->routes.size() <= from.port)
                    src->routes.resize(from.port + 1u);
                src->routes[from.port].push_back(c.to);
            }
}

void Engine::rebuild_outlet(PortRef from)
{
    Slot *src = slots_.find(from.node);
    if (!src)
        return; // no node, nothing can leave it
    if (src->proxy) {
        rebuild_routes(); // a proxy's connections start at its `outlet` nodes inside
        return;
    }
    std::vector<PortRef> targets;
    for (const Connection &c : patch_.graph.outgoing(from))
        targets.push_back(c.to);
    if (src->routes.size() <= from.port)
        src->routes.resize(from.port + 1u);
    src->routes[from.port] = std::move(targets);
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
    for (const NodeId id : all) {
        Slot *slot = slots_.find(id);
        std::optional<Value> state =
            slot ? std::exchange(slot->carried_state, std::nullopt) : std::nullopt;
        started.emplace_back(id, invoke(id, [&state](Node &n, Ctx &ctx) {
                                 if (state)
                                     n.load_state(ctx, std::move(*state));
                                 n.on_start(ctx);
                             }));
    }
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
    slots_.for_each([this](NodeId, Slot &slot) { stop_slot(slot); });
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
        const Slot *from = slots_.find(c.from.node);
        const Slot *to = slots_.find(c.to.node);
        return from && c.from.port < from->ports.outlets.size() && to &&
               c.to.port < to->ports.inlets.size();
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
        Slot *slot = slots_.find(id);
        if (p && slot)
            slot->policy = *p;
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
            Slot *slot = slots_.find(id);
            if (!p || !slot)
                return false;
            slot->policy = *p;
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
    return apply_graph(target, {});
}

std::vector<std::string> Engine::apply_graph(const Graph &target, const std::set<NodeId> &keep)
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
        const bool args_only = cur->ty == def.ty && same_sub && keep.contains(id);
        const bool recreate_it =
            cur->ty != def.ty || (cur->args != def.args && !args_only) || !same_sub;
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

bool Engine::takes_ui(NodeId id) const
{
    const Slot *s = slots_.find(id);
    return s && (s->widget || s->ui);
}

const std::string *Engine::widget(NodeId id) const
{
    const Slot *s = slots_.find(id);
    return s && s->widget ? &*s->widget : nullptr;
}

void Engine::ui_input(NodeId id, Value value)
{
    auto emits = invoke(id, [&](Node &n, Ctx &ctx) { n.on_ui(ctx, std::move(value)); });
    cascade(id, std::move(emits));
}

void Engine::ui_restore(NodeId id, Value value)
{
    (void)invoke(id, [&](Node &n, Ctx &ctx) { n.on_ui(ctx, std::move(value)); });
}

std::optional<Value> Engine::ui_state(NodeId id)
{
    Slot *s = slots_.find(id);
    if (!s)
        return std::nullopt;
    try {
        return s->node->ui_state();
    } catch (const std::exception &e) { // T7
        set_error(id, e.what());
    } catch (...) {
        set_error(id, "unknown exception");
    }
    return std::nullopt;
}

std::optional<Value> Engine::export_data(NodeId id)
{
    Slot *s = slots_.find(id);
    if (!s)
        return std::nullopt;
    try {
        return s->node->export_data();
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

std::vector<Engine::UiUpdate> Engine::take_ui_frame(bool states, bool series)
{
    std::vector<UiUpdate> out;
    for (const NodeId id : std::exchange(ui_dirty_, {})) {
        UiUpdate u{id, std::nullopt, std::nullopt};
        if (series) {
            if (Slot *s = slots_.find(id)) {
                try {
                    u.series = s->node->ui_series();
                } catch (const std::exception &e) { // T7
                    set_error(id, e.what());
                } catch (...) {
                    set_error(id, "unknown exception");
                }
            }
        }
        if (states || !u.series)
            u.state = ui_state(id);
        if (u.state || u.series)
            out.push_back(std::move(u));
    }
    return out;
}

std::vector<std::pair<NodeId, Value>> Engine::all_ui_states()
{
    std::vector<NodeId> ids; // ascending: for_each walks the ids in order
    slots_.for_each([&ids](NodeId id, const Slot &slot) {
        if (slot.widget || slot.ui)
            ids.push_back(id);
    });
    std::vector<std::pair<NodeId, Value>> out;
    for (const NodeId id : ids)
        if (auto v = ui_state(id))
            out.emplace_back(id, std::move(*v));
    return out;
}

bool Engine::is_preset_widget(std::string_view kind) noexcept
{
    for (const std::string_view k :
         {"toggle", "valve", "number", "slider", "knob", "textedit", "menu", "radio"})
        if (kind == k)
            return true;
    return false;
}

std::vector<PresetValue> Engine::preset_values()
{
    std::vector<PresetValue> out;
    std::vector<NodeId> ids;
    slots_.for_each([&ids](NodeId id, const Slot &slot) {
        if (slot.widget && is_preset_widget(*slot.widget))
            ids.push_back(id);
    });
    for (const NodeId id : ids) {
        auto path = local_path(id);
        if (!path)
            continue; // a copy of a clone but the first
        if (auto v = ui_state(id))
            out.push_back({std::move(*path), std::move(*v)});
    }
    std::ranges::sort(out, {}, &PresetValue::path);
    return out;
}

std::size_t Engine::recall(const Preset &preset, bool emit)
{
    std::size_t n = 0;
    for (const PresetValue &pv : preset.values) {
        std::optional<NodeId> id;
        for (const NodeId local : pv.path) {
            id = visible_id(id, local);
            if (!id)
                break;
        }
        if (!id)
            continue;
        const std::string *kind = widget(*id);
        if (!kind || !is_preset_widget(*kind))
            continue;
        if (emit)
            ui_input(*id, pv.value);
        else
            ui_restore(*id, pv.value);
        ++n;
    }
    return n;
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
    if (const std::unique_ptr<Slot> slot = slots_.take(id)) {
        unlisten_all(id);
        stop_slot(*slot);
    }
    ui_dirty_.erase(id);
    rebuild_routes();
    return std::move(*def);
}

std::expected<void, EngineError> Engine::check_ports(PortRef from, PortRef to) const
{
    const Slot *src = slots_.find(from.node);
    if (!src)
        return std::unexpected(no_node(from.node));
    const Slot *dst = slots_.find(to.node);
    if (!dst)
        return std::unexpected(no_node(to.node));
    if (from.port >= src->ports.outlets.size())
        return std::unexpected(EngineError{EngineError::Kind::NoOutlet,
                                           "node " + node_label(from.node) + " has no outlet " +
                                               std::to_string(from.port)});
    if (to.port >= dst->ports.inlets.size())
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
    if (Slot *s = slots_.find(id))
        set_error(id, *s, std::move(message));
}

void Engine::set_error(NodeId id, Slot &slot, std::string message)
{
    if (slot.error == message)
        return;
    slot.error = message;
    events_.push_back(EngineEvent::node_error(id, std::move(message)));
}

void Engine::push_emits(NodeId from, Slot *src, std::vector<Emit> &emits,
                        std::vector<Delivery> &stack)
{
    const std::size_t base = stack.size();
    const std::size_t n_out = src ? src->ports.outlets.size() : 0;
    for (Emit &e : emits) {
        if (e.kind == Emit::Kind::Out) {
            if (e.outlet >= n_out) {
                if (src)
                    set_error(from, *src,
                              "internal: emit to nonexistent outlet " + std::to_string(e.outlet));
                continue;
            }
            if (!taps_.empty()) {
                const PortRef port{
                    from, static_cast<std::uint16_t>(std::min<std::size_t>(e.outlet, 0xFFFF))};
                if (const auto t = taps_.find(port); t != taps_.end())
                    for (const TapId id : t->second)
                        tap_values_.insert_or_assign(id, e.value);
            }
            if (e.outlet < src->routes.size()) {
                const std::vector<PortRef> &targets = src->routes[e.outlet];
                // a copy for every target but the last, which takes the value itself
                for (std::size_t i = 0; i + 1 < targets.size(); ++i)
                    stack.emplace_back(targets[i], e.value, Symbol(), false);
                if (!targets.empty())
                    stack.emplace_back(targets.back(), std::move(e.value), Symbol(), false);
            }
        } else if (const auto b = buses_.find(e.bus); b != buses_.end()) {
            const Symbol bus = Symbol::intern(e.bus);
            for (const NodeId node : b->second)
                stack.emplace_back(PortRef{node, 0}, e.value, bus, true);
        }
    }
    emits.clear();
    // The first emitted, first connected goes on top.
    std::reverse(stack.begin() + static_cast<std::ptrdiff_t>(base), stack.end());
}

void Engine::deliver(PortRef to, Slot &slot, Value &&value, std::vector<Emit> &out)
{
    const std::size_t inlet = to.port;
    if (inlet >= slot.ports.inlets.size()) {
        set_error(to.node, slot, "no inlet " + std::to_string(inlet));
        return;
    }
    const PortSpec &spec = slot.ports.inlets[inlet];
    // `any` takes every value as it is, `number` every number: no round trip through coerce
    if (spec.ty != PortType::Any && !(spec.ty == PortType::Number && value.is_number())) {
        auto coerced = coerce(spec.ty, std::move(value));
        if (!coerced) {
            set_error(to.node, slot,
                      "inlet " + std::to_string(inlet) + " `" + spec.name + "` expects " +
                          std::string(port_type_name(coerced.error().expected)) + ", got " +
                          std::string(coerced.error().value.type_name()));
            return;
        }
        value = std::move(*coerced);
    }
    invoke_into(to.node, slot, out,
                [&](Node &n, Ctx &ctx) { n.on_input(ctx, inlet, std::move(value)); });
}

void Engine::cascade(NodeId origin, std::vector<Emit> emits)
{
    std::vector<Delivery> stack = std::exchange(stack_, {});
    stack.clear();
    push_emits(origin, slots_.find(origin), emits, stack);
    run_stack(std::move(stack));
}

void Engine::cascade_from(PortRef to, Value value)
{
    std::vector<Delivery> stack = std::exchange(stack_, {});
    stack.clear();
    stack.emplace_back(to, std::move(value), Symbol(), false);
    run_stack(std::move(stack));
}

void Engine::run_stack(std::vector<Delivery> stack)
{
    ++metrics_.cascades;
    std::uint64_t deliveries = 0;
    // One buffer for what every callback of the cascade emits (taken, not shared: a cascade
    // started from inside one would get a fresh one).
    std::vector<Emit> emits = std::exchange(emits_, {});
    while (!stack.empty()) {
        Delivery &top = stack.back();
        const PortRef to = top.to;
        const bool on_bus = top.on_bus;
        Value value = std::move(top.value);
        const Symbol bus = top.bus;
        stack.pop_back();
        ++deliveries;
        if (deliveries > limits_.max_deliveries || stack.size() >= limits_.max_stack) {
            ++metrics_.aborted_cascades;
            set_error(to.node, "cascade aborted after " + std::to_string(deliveries) +
                                   " deliveries (stack " + std::to_string(stack.size()) +
                                   "): feedback loop?");
            stack.clear();
            break;
        }
        Slot *slot = slots_.find(to.node);
        if (!slot)
            continue; // removed while the cascade ran: skipped silently
        if (on_bus) {
            invoke_into(to.node, *slot, emits,
                        [&](Node &n, Ctx &ctx) { n.on_named(ctx, bus.view(), std::move(value)); });
        } else {
            if (slot->proxy) {
                if (auto targets = redirect(*slot, to)) {
                    // an inlet of a subpatch: on to the `inlet` nodes inside (first copy first)
                    for (auto it = targets->rbegin(); it != targets->rend(); ++it)
                        stack.emplace_back(*it, value, Symbol(), false);
                    continue;
                }
            }
            deliver(to, *slot, std::move(value), emits);
        }
        push_emits(to.node, slot, emits, stack);
        metrics_.max_stack = std::max(metrics_.max_stack, stack.size());
    }
    metrics_.deliveries += deliveries;
    stack_ = std::move(stack);
    emits.clear();
    emits_ = std::move(emits);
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
        const Slot *slot = slots_.find(t->node);
        if (slot && slot->generation == t->generation) {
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
        const Slot *slot = slots_.find(a->node);
        if (!slot || slot->generation != a->generation)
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
