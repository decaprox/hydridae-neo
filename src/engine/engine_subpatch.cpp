// Subpatches and abstractions at run time (03-engine §10, ADR-0009): nodes inside a node.
//
// A node that holds a graph (`p`, an abstraction instance, `clone`) is a *proxy*: its slot has the
// ports of the graph but never runs. The graph's nodes are installed as hidden nodes with engine
// ids from hidden_base up; what is delivered to a proxy inlet goes to the `inlet` node inside, and
// what leaves a proxy outlet leaves the `outlet` node inside, so a message crosses the border
// without extra scheduling: the whole thing is one depth-first cascade.
#include <algorithm>

#include "hy/engine/engine.hpp"

namespace hy {
namespace {

constexpr std::size_t max_depth = 16;    // a recursive abstraction is cut off here
constexpr std::int64_t max_copies = 256; // largest `clone` count

std::string plain_text(const Value &v)
{
    if (const auto *s = v.get_if<Symbol>())
        return std::string(s->view());
    if (const auto *s = v.get_if<StringPtr>())
        return **s;
    return to_string(v);
}

/// `g` with every `#…` in its nodes replaced (nested subpatches included).
std::shared_ptr<const Graph> subst_graph(const Graph &g, subpatch::Subst &s)
{
    auto out = std::make_shared<Graph>();
    for (const auto &[id, n] : g.nodes()) {
        NodeDef d = n;
        for (Value &a : d.args)
            a = s.apply(a);
        d.attrs = s.apply_attrs(d.attrs);
        if (d.sub)
            d.sub = subst_graph(*d.sub, s);
        (void)out->insert_node(std::move(d));
    }
    for (const Connection &c : g.connections())
        (void)out->insert_connection(c);
    return out;
}

bool same_definition(const NodeDef &a, const NodeDef &b)
{
    const bool same_sub = a.sub == b.sub || (a.sub && b.sub && *a.sub == *b.sub);
    return a.ty == b.ty && a.args == b.args && a.attrs == b.attrs && same_sub;
}

} // namespace

NodeId Engine::Hidden::id(NodeId owner, std::uint32_t copy, NodeId local)
{
    const HiddenKey key{owner, copy, local};
    if (const auto it = ids.find(key); it != ids.end())
        return it->second;
    const NodeId id{hidden_base + next_id++};
    ids.emplace(key, id);
    info.emplace(id, key);
    return id;
}

std::int64_t Engine::Hidden::instance(NodeId owner, std::uint32_t copy)
{
    const auto key = std::make_pair(owner, copy);
    if (const auto it = instances.find(key); it != instances.end())
        return it->second;
    instances.emplace(key, ++next_instance);
    return next_instance;
}

std::optional<std::expected<Instance, std::string>>
Engine::subpatch_instance(const NodeDef &def) const
{
    if (def.ty == subpatch::subpatch_type) {
        const std::shared_ptr<const Graph> g = def.sub ? def.sub : std::make_shared<const Graph>();
        Ports ports = subpatch::ports(*g);
        return Instance::make<Proxy>(std::move(ports)).with_subpatch(Subpatch{g, 1, false});
    }
    if (def.ty == "clone")
        return clone_instance(def);
    return std::nullopt;
}

std::expected<Instance, std::string> Engine::clone_instance(const NodeDef &def) const
{
    const std::int64_t count = def.args.empty() ? 0 : def.args[0].to_i64_lossy();
    if (def.args.empty() || count < 1 || count > max_copies)
        return std::unexpected("clone <count 1.." + std::to_string(max_copies) +
                               "> <abstraction> [args\xe2\x80\xa6]");
    if (def.args.size() < 2)
        return std::unexpected("an abstraction name is expected");
    const std::string name = plain_text(def.args[1]);
    const auto factory = registry_.get(name);
    if (!factory)
        return std::unexpected("unknown abstraction `" + name + "`");
    auto inner = factory->create(std::span<const Value>(def.args).subspan(2), def.attrs);
    if (!inner)
        return std::unexpected(std::move(inner.error()));
    if (!inner->subpatch)
        return std::unexpected("`" + name + "` is not an abstraction");
    Ports ports = Ports().cold("target", PortType::Int, "0: every copy, k: only copy k");
    ports.inlets.insert(ports.inlets.end(), inner->ports.inlets.begin(), inner->ports.inlets.end());
    ports.outlets = inner->ports.outlets;
    return Instance::make<Proxy>(std::move(ports))
        .with_subpatch(Subpatch{inner->subpatch->graph, static_cast<std::size_t>(count), true});
}

std::optional<std::string> Engine::expand(const NodeDef &def, const Subpatch &sp)
{
    const NodeId owner = def.id;
    if (depth(owner) >= max_depth) {
        drop_children(owner);
        return "nested more than " + std::to_string(max_depth) +
               " levels deep: is the abstraction recursive?";
    }
    // An abstraction sees its arguments as #1…; a plain subpatch shares its parent's.
    const bool substitute = def.ty != subpatch::subpatch_type;
    std::span<const Value> args = def.args;
    if (def.ty == "clone")
        args = args.size() > 2 ? args.subspan(2) : std::span<const Value>{};

    std::vector<NodeDef> desired;
    std::vector<Connection> conns;
    std::set<std::size_t> missing;
    const std::size_t copies = std::max<std::size_t>(sp.copies, 1);
    for (std::size_t copy = 0; copy < copies; ++copy) {
        const auto copy_no = static_cast<std::uint32_t>(copy);
        subpatch::Subst subst(args, hidden_.instance(owner, copy_no));
        subst.index = static_cast<std::int64_t>(copy + 1);
        subst.count = static_cast<std::int64_t>(copies);
        for (const auto &[lid, n] : sp.graph->nodes()) {
            NodeDef d = n;
            d.id = hidden_.id(owner, copy_no, n.id);
            d.panel = std::nullopt;
            if (substitute) {
                for (Value &a : d.args)
                    a = subst.apply(a);
                d.attrs = subst.apply_attrs(d.attrs);
                if (d.sub)
                    d.sub = subst_graph(*d.sub, subst);
            }
            desired.push_back(std::move(d));
        }
        for (const Connection &c : sp.graph->sorted_connections()) {
            const auto a = hidden_.ids.find({owner, copy_no, c.from.node});
            const auto b = hidden_.ids.find({owner, copy_no, c.to.node});
            if (a != hidden_.ids.end() && b != hidden_.ids.end())
                conns.push_back(
                    {PortRef{a->second, c.from.port}, PortRef{b->second, c.to.port}, c.order});
        }
        missing.insert(subst.missing.begin(), subst.missing.end());
    }
    std::vector<std::string> problems = reconcile(owner, std::move(desired), std::move(conns));
    if (!missing.empty()) {
        std::string list;
        for (const std::size_t n : missing)
            list += (list.empty() ? "#" : ", #") + std::to_string(n);
        problems.push_back("argument " + list + " not given (read as 0)");
    }
    Links links = links_for(owner, sp);
    if (const auto slot = slots_.find(owner); slot != slots_.end())
        slot->second.proxy = std::move(links);
    rebuild_routes();
    if (problems.empty())
        return std::nullopt;
    std::string joined;
    for (const std::string &p : problems)
        joined += (joined.empty() ? "" : "; ") + p;
    return joined;
}

Engine::Links Engine::links_for(NodeId owner, const Subpatch &sp) const
{
    const subpatch::Interface iface = subpatch::interface(*sp.graph);
    const std::size_t copies = std::max<std::size_t>(sp.copies, 1);
    const auto per_copy = [&](const std::vector<NodeId> &locals) {
        std::vector<std::vector<NodeId>> out;
        for (const NodeId local : locals) {
            std::vector<NodeId> v;
            for (std::size_t c = 0; c < copies; ++c)
                if (const auto it = hidden_.ids.find({owner, static_cast<std::uint32_t>(c), local});
                    it != hidden_.ids.end())
                    v.push_back(it->second);
            out.push_back(std::move(v));
        }
        return out;
    };
    return Links{per_copy(iface.inlets), per_copy(iface.outlets), sp.select ? 1u : 0u, sp.select};
}

std::vector<std::string> Engine::reconcile(NodeId owner, std::vector<NodeDef> desired,
                                           std::vector<Connection> conns)
{
    std::set<NodeId> wanted;
    for (const NodeDef &d : desired)
        wanted.insert(d.id);
    const std::vector<NodeId> old =
        hidden_.children.contains(owner) ? hidden_.children[owner] : std::vector<NodeId>{};
    for (const NodeId id : old)
        if (!wanted.contains(id))
            drop_node(id);
    std::vector<NodeId> ids;
    for (const NodeDef &d : desired)
        ids.push_back(d.id);
    hidden_.children[owner] = std::move(ids);
    // before the installs: a stub infers its ports from these connections
    hidden_.conns[owner] = std::move(conns);

    std::vector<std::string> problems;
    for (NodeDef &d : desired) {
        const auto prev = hidden_.defs.find(d.id);
        const bool unchanged =
            slots_.contains(d.id) && prev != hidden_.defs.end() && same_definition(prev->second, d);
        hidden_.defs.insert_or_assign(d.id, d);
        if (unchanged)
            continue; // the state of an untouched inner node survives edits around it
        if (auto p = install(d)) {
            const auto info = hidden_.info.find(d.id);
            const std::uint32_t local =
                info == hidden_.info.end() ? 0 : std::get<2>(info->second).v;
            problems.push_back("inside, node #" + std::to_string(local) + ": " + *p);
        }
        pending_start_.push_back(d.id);
    }
    std::vector<Connection> ok;
    std::size_t bad = 0;
    for (const Connection &c : hidden_.conns[owner]) {
        if (check_ports(c.from, c.to))
            ok.push_back(c);
        else
            ++bad;
    }
    if (bad > 0) {
        problems.push_back("dropped " + std::to_string(bad) + " inner connection(s): no such port");
        hidden_.conns[owner] = std::move(ok);
    }
    return problems;
}

void Engine::drop_node(NodeId id)
{
    drop_children(id);
    forget(id);
    hidden_.defs.erase(id);
    if (const auto it = slots_.find(id); it != slots_.end()) {
        Slot slot = std::move(it->second);
        slots_.erase(it);
        unlisten_all(id);
        stop_slot(slot);
    }
}

void Engine::drop_children(NodeId owner)
{
    if (const auto it = hidden_.children.find(owner); it != hidden_.children.end()) {
        const std::vector<NodeId> kids = std::move(it->second);
        hidden_.children.erase(it);
        for (const NodeId child : kids)
            drop_node(child);
    }
    hidden_.conns.erase(owner);
    if (const auto slot = slots_.find(owner); slot != slots_.end())
        slot->second.proxy.reset();
}

void Engine::forget(NodeId owner)
{
    const auto lo = hidden_.ids.lower_bound(HiddenKey{owner, 0, NodeId{0}});
    auto hi = lo;
    while (hi != hidden_.ids.end() && std::get<0>(hi->first) == owner) {
        hidden_.info.erase(hi->second);
        ++hi;
    }
    hidden_.ids.erase(lo, hi);
    std::erase_if(hidden_.instances, [owner](const auto &kv) { return kv.first.first == owner; });
}

std::optional<std::vector<PortRef>> Engine::redirect(PortRef to) const
{
    const auto it = slots_.find(to.node);
    if (it == slots_.end() || !it->second.proxy)
        return std::nullopt;
    const Slot &slot = it->second;
    const Links &links = *slot.proxy;
    if (to.port < links.offset)
        return std::nullopt; // the proxy's own `target` inlet
    const std::size_t k = to.port - links.offset;
    if (k >= links.inlets.size())
        return std::nullopt;
    const std::vector<NodeId> &per_copy = links.inlets[k];
    std::int64_t selected = 0;
    if (links.select && !slot.inputs.slots.empty() && slot.inputs.slots[0]) {
        const std::int64_t s = slot.inputs.slots[0]->to_i64_lossy();
        if (s >= 1)
            selected = s;
    }
    std::vector<PortRef> out;
    if (selected >= 1) {
        const auto i = static_cast<std::size_t>(selected - 1);
        if (i < per_copy.size())
            out.push_back(PortRef{per_copy[i], 0});
    } else {
        for (const NodeId n : per_copy)
            out.push_back(PortRef{n, 0});
    }
    return out;
}

std::vector<PortRef> Engine::emission_ports(PortRef p) const
{
    const auto it = slots_.find(p.node);
    if (it != slots_.end() && it->second.proxy && p.port < it->second.proxy->outlets.size()) {
        std::vector<PortRef> out;
        for (const NodeId n : it->second.proxy->outlets[p.port])
            out.push_back(PortRef{n, 0});
        return out;
    }
    return {p};
}

std::size_t Engine::depth(NodeId id) const
{
    std::size_t d = 0;
    for (auto it = hidden_.info.find(id); it != hidden_.info.end(); it = hidden_.info.find(id)) {
        ++d;
        id = std::get<0>(it->second);
    }
    return d;
}

NodeId Engine::root_of(NodeId id) const
{
    for (auto it = hidden_.info.find(id); it != hidden_.info.end(); it = hidden_.info.find(id))
        id = std::get<0>(it->second);
    return id;
}

std::vector<NodeId> Engine::recreate_hidden(const std::function<bool(const NodeDef &)> &pred)
{
    std::vector<NodeId> ids;
    for (const auto &[id, d] : hidden_.defs)
        if (slots_.contains(id) && pred(d))
            ids.push_back(id);
    std::ranges::sort(ids);
    for (const NodeId id : ids) {
        const NodeDef d = hidden_.defs.at(id);
        install(d);
        pending_start_.push_back(id);
    }
    return ids;
}

std::vector<NodeId> Engine::recreate_nodes(const std::function<bool(const NodeDef &)> &pred)
{
    std::vector<NodeId> ids;
    for (const auto &[id, def] : patch_.graph.nodes())
        if (pred(def))
            ids.push_back(id);
    for (const NodeId id : ids)
        (void)recreate(id);
    // nodes inside abstractions too
    std::vector<NodeId> inside = recreate_hidden(pred);
    if (!inside.empty()) {
        rebuild_routes();
        start_nodes({});
    }
    ids.insert(ids.end(), inside.begin(), inside.end());
    return ids;
}

std::vector<EngineEvent> Engine::propagate(std::vector<EngineEvent> events)
{
    if (hidden_.info.empty())
        return events;
    std::vector<EngineEvent> out;
    out.reserve(events.size());
    for (EngineEvent &e : events) {
        const bool hidden_node = e.node && is_hidden(*e.node);
        if (e.kind == EngineEvent::Kind::NodeError && hidden_node) {
            const NodeId root = root_of(*e.node);
            const std::string text = "inside: " + e.text;
            out.push_back(e);
            const auto slot = slots_.find(root);
            if (slot != slots_.end() && slot->second.error != text) {
                slot->second.error = text;
                out.push_back(EngineEvent::node_error(root, text));
            }
        } else if (e.kind == EngineEvent::Kind::NodeOk && hidden_node) {
            const NodeId root = root_of(*e.node);
            out.push_back(e);
            bool still_broken = false;
            for (const auto &[id, key] : hidden_.info) {
                const auto s = slots_.find(id);
                if (root_of(id) == root && s != slots_.end() && s->second.error) {
                    still_broken = true;
                    break;
                }
            }
            const auto slot = slots_.find(root);
            if (!still_broken && slot != slots_.end() && slot->second.error &&
                slot->second.error->starts_with("inside: ")) {
                slot->second.error.reset();
                out.push_back(EngineEvent::node_ok(root));
            }
        } else {
            out.push_back(std::move(e));
        }
    }
    return out;
}

std::optional<std::vector<NodeId>> Engine::local_path(NodeId id) const
{
    if (!is_hidden(id)) {
        if (!patch_.graph.node(id))
            return std::nullopt;
        return std::vector<NodeId>{id};
    }
    const auto it = hidden_.info.find(id);
    if (it == hidden_.info.end() || std::get<1>(it->second) != 0)
        return std::nullopt;
    auto path = local_path(std::get<0>(it->second));
    if (!path)
        return std::nullopt;
    path->push_back(std::get<2>(it->second));
    return path;
}

std::optional<NodeId> Engine::visible_id(std::optional<NodeId> owner, NodeId local) const
{
    if (!owner)
        return patch_.graph.node(local) ? std::optional(local) : std::nullopt;
    const auto it = hidden_.ids.find({*owner, 0, local});
    return it == hidden_.ids.end() ? std::nullopt : std::optional(it->second);
}

std::optional<NodeId> Engine::owner_of(NodeId id) const
{
    const auto it = hidden_.info.find(id);
    return it == hidden_.info.end() ? std::nullopt : std::optional(std::get<0>(it->second));
}

} // namespace hy
