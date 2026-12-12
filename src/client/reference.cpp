#include "hy/client/reference.hpp"

#include <algorithm>
#include <filesystem>

#include "hy/core/subpatch.hpp"

namespace hy::client {

using namespace protocol;

void NodeHints::learn(const Snapshot &s)
{
    for (const NodeView &n : s.nodes)
        by_text.insert_or_assign(n.text, Known{n.ports, n.widget});
}

ReferenceTransport::ReferenceTransport(Patch patch, std::string path, std::vector<NodeDoc> types,
                                       NodeHints hints)
    : patch_(std::move(patch))
    , path_(std::move(path))
    , hints_(std::move(hints))
{
    Welcome w;
    w.engine_version = "none: open for reference";
    w.session = 1;
    w.role = Role::Viewer;
    w.node_types = std::move(types);
    w.snapshot = snapshot();
    out_.emplace_back(std::move(w));
    out_.emplace_back(Lock{std::nullopt, Role::Viewer});
}

const Graph *ReferenceTransport::graph() const
{
    const Graph *g = &patch_.graph;
    for (const NodeId id : scope_) {
        const NodeDef *d = g->node(id);
        if (!d || !d->sub)
            return nullptr;
        g = d->sub.get();
    }
    return g;
}

NodeView ReferenceTransport::view(const NodeDef &d, const Graph &g) const
{
    NodeView v;
    v.id = d.id;
    v.ty = d.ty;
    v.text = d.text();
    v.pos = d.pos;
    v.args = d.args;
    v.attrs = d.attrs;
    v.panel = d.panel;
    if (const auto it = hints_.by_text.find(v.text); it != hints_.by_text.end()) {
        v.ports = it->second.ports;
        v.widget = it->second.widget;
    } else if (hints_.widget_kinds.contains(d.ty)) {
        v.widget = d.ty;
    }
    // a subpatch has the ports of its `inlet` and `outlet` nodes
    if (d.sub && v.ports.inlets.empty() && v.ports.outlets.empty())
        for (const auto &[id, n] : d.sub->nodes()) {
            if (n.ty == subpatch::inlet_type)
                v.ports.inlets.push_back({"", PortType::Any, true, ""});
            else if (n.ty == subpatch::outlet_type)
                v.ports.outlets.push_back({"", PortType::Any, false, ""});
        }
    // never fewer ports than the connections use (what a file says of them)
    for (const Connection &c : g.connections()) {
        if (c.from.node == d.id)
            while (v.ports.outlets.size() <= c.from.port)
                v.ports.outlets.push_back({"", PortType::Any, false, ""});
        if (c.to.node == d.id)
            while (v.ports.inlets.size() <= c.to.port)
                v.ports.inlets.push_back({"", PortType::Any, true, ""});
    }
    return v;
}

Snapshot ReferenceTransport::snapshot() const
{
    Snapshot s;
    s.revision = revision_;
    s.doc.path = path_;
    s.doc.name =
        patch_.meta.name.empty() ? std::filesystem::path(path_).stem().string() : patch_.meta.name;
    const Graph *g = graph();
    if (!g)
        return s;
    for (const auto &[id, d] : g->nodes())
        if (!d.ty.starts_with("__"))
            s.nodes.push_back(view(d, *g));
    s.connections = g->sorted_connections();
    const Graph *at = &patch_.graph;
    for (const NodeId id : scope_) {
        const NodeDef *d = at->node(id);
        std::string name = "p";
        if (d && !d->args.empty())
            name = to_string(d->args[0]);
        s.scope.push_back(ScopeStep{id, std::move(name)});
        at = d && d->sub ? d->sub.get() : at;
    }
    return s;
}

void ReferenceTransport::send(ClientMsg msg)
{
    auto *r = std::get_if<ClientRequest>(&msg);
    if (!r)
        return; // Hello, Options and subscriptions: nothing runs, no value ever comes
    const auto answer = [&]() -> Response {
        if (const auto *c = std::get_if<req::Copy>(&r->req)) {
            const Graph *g = graph();
            if (!g)
                return res::Error{"the open subpatch is gone"};
            for (const NodeId id : c->nodes)
                if (!g->node(id))
                    return res::Error{"#" + std::to_string(id.v) + " is not in the open graph"};
            auto text = fragment_json(*g, c->nodes);
            if (!text)
                return res::Error{text.error()};
            return res::Fragment{std::move(*text)};
        }
        if (const auto *e = std::get_if<req::EnterSub>(&r->req)) {
            const Graph *g = graph();
            const NodeDef *d = g ? g->node(e->node) : nullptr;
            if (!d)
                return res::Error{"no node #" + std::to_string(e->node.v)};
            if (d->ty != subpatch::subpatch_type || !d->sub)
                return res::Error{"`" + d->text() + "` is not a subpatch"};
            scope_.push_back(e->node);
            ++revision_;
            out_.emplace_back(snapshot());
            return res::Ok{};
        }
        if (std::holds_alternative<req::ExitSub>(r->req)) {
            if (scope_.empty())
                return res::Error{"already at the top level"};
            scope_.pop_back();
            ++revision_;
            out_.emplace_back(snapshot());
            return res::Ok{};
        }
        return res::Error{std::string(refusal)};
    };
    Response result = answer();
    out_.emplace_back(Reply{r->id, std::move(result)});
}

std::optional<NetEvent> ReferenceTransport::poll()
{
    if (out_.empty())
        return std::nullopt;
    NetEvent e = std::move(out_.front());
    out_.pop_front();
    return e;
}

} // namespace hy::client
