#include "hy/hub/hub.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

#include "hy/core/subpatch.hpp"
#include "hy/core/text.hpp"

namespace fs = std::filesystem;

namespace hy::hub {

using namespace protocol;

namespace {

/// X-41: a widget state with its f64 arrays as f32 (for a client that asked `Options::f32`).
Value arrays_to_f32(const Value &v)
{
    if (const auto *a = v.get_if<Array>()) {
        if (a->kind() != Array::Kind::F64)
            return v;
        const auto &d = std::get<std::vector<double>>(a->data());
        std::vector<float> f(d.size());
        std::ranges::transform(d, f.begin(), [](double x) { return static_cast<float>(x); });
        return Value::array(Array::f32(std::move(f)));
    }
    if (const auto *l = v.get_if<ListPtr>()) {
        std::vector<Value> out;
        out.reserve((*l)->size());
        for (const Value &x : **l)
            out.push_back(arrays_to_f32(x));
        return Value::list(std::move(out));
    }
    return v;
}

UiStates states_to_f32(const UiStates &u)
{
    UiStates out;
    out.items.reserve(u.items.size());
    for (const auto &[id, v] : u.items)
        out.items.emplace_back(id, arrays_to_f32(v));
    return out;
}

SeriesUpdate series_update(NodeId id, SeriesFrame f)
{
    SeriesUpdate u{id, f.reset, f.keep_from, {}};
    u.series.reserve(f.series.size());
    for (auto &p : f.series)
        u.series.push_back(SeriesPoints{std::move(p.x), std::move(p.y)});
    return u;
}

constexpr std::size_t undo_depth = 200;
constexpr std::size_t max_logs_per_flush = 200;
constexpr std::string_view patch_ext = ".hyp";
/// Widget states are sent at most this often.
constexpr std::chrono::milliseconds ui_period{33};

std::string id_text(NodeId id)
{
    return "#" + std::to_string(id.v);
}

std::expected<NodeDef, std::string> def_from_text(const std::string &text)
{
    auto b = parse_box(text);
    if (!b)
        return std::unexpected(b.error().message());
    NodeDef def(b->ty, std::move(b->args));
    def.attrs = std::move(b->attrs);
    return def;
}

/// Inserts a fragment with fresh ids; returns the new ids (ascending).
std::vector<NodeId> paste(Graph &g, const Graph &frag, std::array<float, 2> offset)
{
    std::map<NodeId, NodeId> map;
    for (const auto &[id, d] : frag.nodes()) {
        NodeDef nd = d;
        nd.pos = {d.pos[0] + offset[0], d.pos[1] + offset[1]};
        map.emplace(id, g.add_node(std::move(nd)));
    }
    for (const Connection &c : frag.sorted_connections()) {
        const auto a = map.find(c.from.node);
        const auto b = map.find(c.to.node);
        if (a != map.end() && b != map.end())
            (void)g.connect(PortRef{a->second, c.from.port}, PortRef{b->second, c.to.port});
    }
    std::vector<NodeId> ids;
    for (const auto &[old, fresh] : map)
        ids.push_back(fresh);
    std::ranges::sort(ids);
    return ids;
}

std::vector<NodeDoc> docs_of(const Engine &e)
{
    std::vector<NodeDoc> out;
    for (const NodeDoc *d : const_cast<Engine &>(e).registry().docs())
        out.push_back(*d);
    return out;
}

protocol::res::Presets preset_names(const Engine &e)
{
    protocol::res::Presets out;
    for (const Preset &p : e.presets())
        out.names.push_back(p.name);
    return out;
}

} // namespace

Hub::Hub(HubConfig config, const Engine &engine)
    : config_(std::move(config))
    , session_(static_cast<std::uint64_t>(std::llabs(Timestamp::now().ns_since_epoch)))
    , node_types_(docs_of(engine))
{
    if (config_.lsp)
        lsp_ = std::make_unique<LspHost>(*config_.lsp);
}

void Hub::refresh_types(Engine &e)
{
    node_types_ = docs_of(e);
    broadcast(NodeTypes{node_types_});
    publish(e);
}

// ------------------------------------------------------------ snapshot & diffs

DocInfo Hub::doc_info(const Engine &e) const
{
    return DocInfo{path_, e.patch().meta.name, dirty_, !undo_.empty(), !redo_.empty()};
}

NodeView Hub::node_view(const Engine &e, const NodeDef &n, NodeId id)
{
    NodeView v;
    v.id = id;
    v.ty = n.ty;
    v.text = n.text();
    v.pos = n.pos;
    if (const Ports *p = e.ports(id))
        v.ports = *p;
    if (const auto *err = e.node_error(id))
        v.error = *err;
    if (const auto *st = e.node_status(id))
        v.status = *st;
    v.args = n.args;
    v.attrs = n.attrs;
    if (const auto *w = e.widget(id))
        v.widget = *w;
    v.panel = n.panel;
    return v;
}

const NodeDef *Hub::def_at(const Engine &e, NodeId id)
{
    const auto path = e.local_path(id);
    if (!path)
        return nullptr;
    const Graph *g = &e.patch().graph;
    const NodeDef *def = nullptr;
    for (std::size_t i = 0; i < path->size(); ++i) {
        def = g->node((*path)[i]);
        if (!def)
            return nullptr;
        if (i + 1 < path->size()) {
            if (!def->sub)
                return nullptr;
            g = def->sub.get();
        }
    }
    return def;
}

const Graph *Hub::graph_in(const Engine &e, const std::vector<NodeId> &scope)
{
    const Graph *g = &e.patch().graph;
    if (!scope.empty()) {
        const auto path = e.local_path(scope.back());
        if (!path)
            return nullptr;
        for (const NodeId local : *path) {
            const NodeDef *d = g->node(local);
            if (!d || !d->sub)
                return nullptr;
            g = d->sub.get();
        }
    }
    return g;
}

std::size_t Hub::valid_depth(const Engine &e, const std::vector<NodeId> &scope)
{
    for (std::size_t n = scope.size() + 1; n-- > 0;) {
        const std::vector<NodeId> prefix(scope.begin(), scope.begin() + static_cast<long>(n));
        if (graph_in(e, prefix))
            return n;
    }
    return 0;
}

std::expected<NodeId, std::string> Hub::local(const Engine &e, NodeId id) const
{
    const std::optional<NodeId> want = scope_.empty() ? std::nullopt : std::optional(scope_.back());
    if (e.owner_of(id) != want)
        return std::unexpected(id_text(id) + " is not in the open graph");
    if (scope_.empty())
        return id;
    const auto path = e.local_path(id);
    if (!path || path->empty())
        return std::unexpected("no node " + id_text(id));
    return path->back();
}

std::expected<std::vector<NodeId>, std::string> Hub::locals(const Engine &e,
                                                            const std::vector<NodeId> &ids) const
{
    std::vector<NodeId> out;
    for (const NodeId id : ids) {
        auto l = local(e, id);
        if (!l)
            return std::unexpected(l.error());
        out.push_back(*l);
    }
    return out;
}

std::expected<PortRef, std::string> Hub::local_port(const Engine &e, PortRef p) const
{
    auto l = local(e, p.node);
    if (!l)
        return std::unexpected(l.error());
    return PortRef{*l, p.port};
}

NodeId Hub::visible(const Engine &e, NodeId local) const
{
    const std::optional<NodeId> owner =
        scope_.empty() ? std::nullopt : std::optional(scope_.back());
    return e.visible_id(owner, local).value_or(local);
}

Snapshot Hub::snapshot(Engine &e) const
{
    return snapshot_in(e, {});
}

Snapshot Hub::snapshot_in(const Engine &e, const std::vector<NodeId> &scope) const
{
    const std::optional<NodeId> owner = scope.empty() ? std::nullopt : std::optional(scope.back());
    const Graph *graph = graph_in(e, scope);
    if (!graph)
        graph = &e.patch().graph;
    Snapshot s;
    s.revision = revision_;
    s.doc = doc_info(e);
    for (const auto &[id, n] : graph->nodes()) {
        if (n.ty.starts_with("__"))
            continue;
        if (const auto vis = e.visible_id(owner, n.id))
            s.nodes.push_back(node_view(e, n, *vis));
    }
    for (const Connection &c : graph->sorted_connections()) {
        const auto from = e.visible_id(owner, c.from.node);
        const auto to = e.visible_id(owner, c.to.node);
        if (from && to)
            s.connections.push_back(
                Connection{PortRef{*from, c.from.port}, PortRef{*to, c.to.port}, c.order});
    }
    for (const NodeId id : scope) {
        std::string name = "p";
        if (const NodeDef *d = def_at(e, id); d && !d->args.empty())
            name = to_string(d->args[0]);
        s.scope.push_back(ScopeStep{id, std::move(name)});
    }
    return s;
}

void Hub::publish(Engine &e)
{
    std::map<std::vector<NodeId>, Snapshot> cache;
    bool sent = false;
    for (auto &[id, c] : clients_) {
        auto it = cache.find(c.scope);
        if (it == cache.end()) {
            Snapshot s = snapshot_in(e, c.scope);
            s.revision = revision_ + 1;
            it = cache.emplace(c.scope, std::move(s)).first;
        }
        if (auto d = c.last.diff(it->second)) {
            c.sink(std::move(*d));
            c.last = it->second;
            sent = true;
        }
    }
    if (sent)
        ++revision_;
}

void Hub::publish_snapshot(Engine &e)
{
    for (const auto &[tap, owner] : taps_)
        e.untap(tap);
    taps_.clear();
    for (auto &[id, c] : clients_) {
        c.subs.clear();
        c.scope.clear();
    }
    ++revision_;
    const Snapshot snap = snapshot(e);
    for (auto &[id, c] : clients_) {
        c.last = snap;
        c.sink(snap);
    }
    broadcast(UiStates{e.all_ui_states()});
}

void Hub::push_snapshot(Engine &e, std::uint64_t client)
{
    const auto it = clients_.find(client);
    if (it == clients_.end())
        return;
    Client &c = it->second;
    for (auto &[sid, sub] : c.subs) {
        e.untap(sub.tap);
        taps_.erase(sub.tap);
    }
    c.subs.clear();
    ++revision_;
    Snapshot snap = snapshot_in(e, c.scope);
    snap.revision = revision_;
    c.last = snap;
    c.sink(std::move(snap));
    c.sink(UiStates{e.all_ui_states()});
}

void Hub::broadcast(const ServerMsg &msg) const
{
    const auto *ui = std::get_if<UiStates>(&msg);
    std::optional<UiStates> narrow; // made once, for every client that takes f32
    for (const auto &[id, c] : clients_) {
        if (ui && c.f32) {
            if (!narrow)
                narrow = states_to_f32(*ui);
            c.sink(*narrow);
        } else {
            c.sink(msg);
        }
    }
}

void Hub::send(std::uint64_t client, ServerMsg msg) const
{
    if (const auto it = clients_.find(client); it != clients_.end()) {
        if (const auto *ui = std::get_if<UiStates>(&msg); ui && it->second.f32)
            msg = states_to_f32(*ui);
        it->second.sink(std::move(msg));
    }
}

void Hub::broadcast_lock() const
{
    std::optional<std::string> editor;
    if (editor_)
        if (const auto it = clients_.find(*editor_); it != clients_.end())
            editor = it->second.name;
    for (const auto &[id, c] : clients_)
        c.sink(Lock{editor, c.role});
}

// ------------------------------------------------------------ clients

void Hub::join(Engine &e, std::uint64_t id, Hello hello, Sink sink)
{
    Role role = Role::Viewer;
    if (hello.role == Role::Editor && !editor_) {
        editor_ = id;
        role = Role::Editor;
    }
    std::optional<std::string> editor;
    if (editor_) {
        if (*editor_ == id)
            editor = hello.client;
        else if (const auto it = clients_.find(*editor_); it != clients_.end())
            editor = it->second.name;
    }
    Snapshot snap = snapshot(e);
    Welcome w;
    w.engine_version = config_.engine_version;
    w.session = session_;
    w.role = role;
    w.editor = std::move(editor);
    w.node_types = node_types_;
    w.snapshot = snap;
    w.ui_states = e.all_ui_states();
    w.viewers_control = config_.viewers_control;
    sink(std::move(w));
    Client c;
    c.name = std::move(hello.client);
    c.role = role;
    c.sink = std::move(sink);
    c.last = std::move(snap);
    if (config_.log)
        config_.log("client " + std::to_string(id) + " '" + c.name + "' joined as " +
                    (role == Role::Editor ? "editor" : "viewer"));
    clients_.emplace(id, std::move(c));
    broadcast_lock();
}

void Hub::leave(Engine &e, std::uint64_t id)
{
    if (lsp_)
        lsp_->drop(id); // its language server goes with it
    if (const auto it = clients_.find(id); it != clients_.end()) {
        if (config_.log)
            config_.log("client " + std::to_string(id) + " '" + it->second.name + "' left");
        for (const auto &[sid, sub] : it->second.subs) {
            e.untap(sub.tap);
            taps_.erase(sub.tap);
        }
        clients_.erase(it);
    }
    if (editor_ == id) {
        editor_.reset();
        broadcast_lock();
    }
}

void Hub::handle(Engine &e, std::uint64_t client, ClientMsg msg)
{
    if (std::holds_alternative<Hello>(msg))
        return;
    if (auto *r = std::get_if<ClientRequest>(&msg)) {
        const bool is_editor = editor_ == client;
        const bool widget_denied = (std::holds_alternative<req::WidgetInput>(r->req) ||
                                    std::holds_alternative<req::RecallPreset>(r->req)) &&
                                   !is_editor && !config_.viewers_control;
        Response result;
        if ((needs_editor(r->req) && !is_editor) || widget_denied) {
            result = res::Error{"read-only: you do not hold the edit lock"};
        } else {
            auto out = request(e, client, std::move(r->req));
            result = out ? std::move(*out) : Response(res::Error{out.error()});
        }
        send(client, Reply{r->id, std::move(result)});
    } else if (const auto *o = std::get_if<Options>(&msg)) {
        // X-41 (compression and the rate are the server's)
        if (const auto it = clients_.find(client); it != clients_.end()) {
            it->second.series = o->series;
            it->second.f32 = o->f32;
        }
    } else if (const auto *s = std::get_if<Subscribe>(&msg)) {
        subscribe(e, client, s->sub, s->outlet, s->max_rate_hz);
    } else if (const auto *u = std::get_if<Unsubscribe>(&msg)) {
        if (const auto it = clients_.find(client); it != clients_.end()) {
            if (const auto sit = it->second.subs.find(u->sub); sit != it->second.subs.end()) {
                e.untap(sit->second.tap);
                taps_.erase(sit->second.tap);
                it->second.subs.erase(sit);
            }
        }
    }
}

void Hub::subscribe(Engine &e, std::uint64_t client, SubId sub, PortRef outlet, float rate)
{
    const Ports *ports = e.ports(outlet.node);
    const bool valid = ports && outlet.port < ports->outlets.size();
    const auto it = clients_.find(client);
    if (it == clients_.end())
        return;
    Client &c = it->second;
    if (!valid) {
        c.sink(Log{outlet.node, "cannot subscribe: no outlet " + id_text(outlet.node) + ":" +
                                    std::to_string(outlet.port)});
        return;
    }
    if (const auto old = c.subs.find(sub); old != c.subs.end()) {
        e.untap(old->second.tap);
        taps_.erase(old->second.tap);
        c.subs.erase(old);
    }
    const TapId tap = e.tap(outlet);
    const float hz = std::isfinite(rate) ? std::clamp(rate, 0.5f, 120.0f) : 30.0f;
    Sub s;
    s.tap = tap;
    s.min_interval =
        std::chrono::nanoseconds(static_cast<std::int64_t>(1e9 / static_cast<double>(hz)));
    c.subs.emplace(sub, std::move(s));
    taps_[tap] = {client, sub};
}

// ------------------------------------------------------------ periodic work

void Hub::flush(Engine &e, Clock::time_point now)
{
    if (lsp_) // what the language servers said, to their clients (X-34)
        for (auto &[client, body] : lsp_->take())
            if (const auto c = clients_.find(client); c != clients_.end())
                c->second.sink(LspMessage{std::move(body)});
    for (auto &[tap, value] : e.take_tap_values()) {
        const auto t = taps_.find(tap);
        if (t == taps_.end())
            continue;
        const auto c = clients_.find(t->second.first);
        if (c == clients_.end())
            continue;
        if (const auto s = c->second.subs.find(t->second.second); s != c->second.subs.end())
            s->second.pending = std::move(value);
    }
    for (auto &[id, c] : clients_) {
        Values batch;
        for (auto &[sid, s] : c.subs) {
            const bool due = !s.last_sent || now - *s.last_sent >= s.min_interval;
            if (due && s.pending) {
                s.last_sent = now;
                batch.items.emplace_back(sid, std::move(*s.pending));
                s.pending.reset();
            }
        }
        if (!batch.items.empty())
            c.sink(std::move(batch));
    }
    if (!last_ui_flush_ || now - *last_ui_flush_ >= ui_period) {
        last_ui_flush_ = now;
        flush_ui(e);
    }
    for (const ServerMsg &m : std::exchange(logs_, {}))
        broadcast(m);
    if (dropped_logs_ > 0) {
        broadcast(Log{std::nullopt,
                      "... " + std::to_string(dropped_logs_) + " log lines dropped (too many)"});
        dropped_logs_ = 0;
    }
}

void Hub::flush_ui(Engine &e)
{
    bool plain = false, series = false;
    for (const auto &[id, c] : clients_)
        (c.series ? series : plain) = true;
    if (!series) {
        auto states = e.take_ui_updates();
        if (!states.empty())
            broadcast(UiStates{std::move(states)});
        return;
    }
    // X-41: strip charts go to the clients that take series as their new points only
    UiStates all, rest; // every state (plain clients); those of nodes without series
    UiSeries frames;
    for (Engine::UiUpdate &u : e.take_ui_frame(plain, true)) {
        if (u.state && plain)
            all.items.emplace_back(u.id, *u.state);
        if (u.series)
            frames.items.push_back(series_update(u.id, std::move(*u.series)));
        else if (u.state)
            rest.items.emplace_back(u.id, std::move(*u.state));
    }
    std::optional<UiStates> rest32;
    for (const auto &[id, c] : clients_) {
        if (!c.series) {
            if (!all.items.empty())
                c.sink(c.f32 ? states_to_f32(all) : all);
            continue;
        }
        if (!rest.items.empty()) {
            if (c.f32 && !rest32)
                rest32 = states_to_f32(rest);
            c.sink(c.f32 ? *rest32 : rest);
        }
        if (!frames.items.empty()) {
            UiSeries m = frames;
            m.f32 = c.f32;
            c.sink(std::move(m));
        }
    }
}

void Hub::on_events(std::vector<EngineEvent> events)
{
    for (EngineEvent &ev : events) {
        switch (ev.kind) {
        case EngineEvent::Kind::Log:
            if (logs_.size() < max_logs_per_flush)
                logs_.push_back(Log{ev.node, std::move(ev.text)});
            else
                ++dropped_logs_;
            break;
        case EngineEvent::Kind::NodeError:
            if (ev.node)
                node_status(*ev.node, std::move(ev.text));
            break;
        case EngineEvent::Kind::NodeOk:
            if (ev.node)
                node_status(*ev.node, std::nullopt);
            break;
        case EngineEvent::Kind::NodeStatus:
            if (!ev.node)
                break;
            for (auto &[id, c] : clients_) {
                const auto n = std::ranges::find_if(
                    c.last.nodes, [&](const NodeView &v) { return v.id == *ev.node; });
                if (n != c.last.nodes.end()) {
                    n->status = ev.status;
                    c.sink(NodeInfo{*ev.node, ev.status});
                }
            }
            break;
        }
    }
}

void Hub::node_status(NodeId node, std::optional<std::string> error)
{
    for (auto &[id, c] : clients_) {
        const auto n =
            std::ranges::find_if(c.last.nodes, [&](const NodeView &v) { return v.id == node; });
        if (n == c.last.nodes.end() || n->error == error)
            continue;
        n->error = error;
        c.sink(NodeStatus{node, error});
    }
}

// ------------------------------------------------------------ requests

template <class R, class F>
std::expected<R, std::string> Hub::edit(Engine &e, F &&f)
{
    Graph before = e.patch().graph;
    Graph root = before;
    Graph *g = &root;
    if (!scope_.empty()) {
        const auto path = e.local_path(scope_.back());
        if (!path)
            return std::unexpected("the open subpatch is gone");
        for (const NodeId local_id : *path) {
            NodeDef *d = g->node_mut(local_id);
            if (!d || !d->sub)
                return std::unexpected("the open subpatch is gone");
            // the subpatch graph is shared and immutable: work on a private copy of it
            auto copy = std::make_shared<Graph>(*d->sub);
            d->sub = copy;
            g = copy.get();
        }
    }
    auto r = f(static_cast<const Engine &>(e), *g);
    if (!r)
        return std::unexpected(std::move(r.error()));
    auto problems = e.apply_graph(root, scope_.empty() ? keep_args_ : std::set<NodeId>{});
    undo_.push_back(std::move(before));
    if (undo_.size() > undo_depth)
        undo_.erase(undo_.begin());
    redo_.clear();
    dirty_ = true;
    report(std::move(problems));
    publish(e);
    return std::move(*r);
}

void Hub::report(std::vector<std::string> problems)
{
    for (std::string &text : problems)
        logs_.push_back(Log{std::nullopt, std::move(text)});
}

std::expected<Response, std::string> Hub::request(Engine &e, std::uint64_t client, Request req)
{
    const auto cit = clients_.find(client);
    scope_ = cit != clients_.end() ? cit->second.scope : std::vector<NodeId>{};
    auto result = request_in_scope(e, client, std::move(req));
    std::vector<NodeId> scope = std::exchange(scope_, {});
    bool changed = false;
    if (const auto it = clients_.find(client); it != clients_.end()) {
        changed = it->second.scope != scope;
        it->second.scope = std::move(scope);
    }
    if (changed)
        push_snapshot(e, client);
    return result;
}

std::expected<Response, std::string> Hub::request_in_scope(Engine &e, std::uint64_t client,
                                                           Request req)
{
    using Out = std::expected<Response, std::string>;
    const auto graph_err = [](const GraphError &x) { return x.message(); };
    return std::visit(
        [&](auto &r) -> Out {
            using T = std::decay_t<decltype(r)>;
            if constexpr (std::same_as<T, req::CreateNode>) {
                auto def = def_from_text(r.text);
                if (!def)
                    return std::unexpected(def.error());
                def->pos = r.pos;
                if (def->ty == subpatch::subpatch_type)
                    def->sub = std::make_shared<const Graph>();
                auto id = edit<NodeId>(
                    e, [&](const Engine &, Graph &g) -> std::expected<NodeId, std::string> {
                        return g.add_node(std::move(*def));
                    });
                if (!id)
                    return std::unexpected(id.error());
                return res::Created{visible(e, *id)};
            } else if constexpr (std::same_as<T, req::SetText>) {
                auto node = local(e, r.node);
                if (!node)
                    return std::unexpected(node.error());
                auto fresh = def_from_text(r.text);
                if (!fresh)
                    return std::unexpected(fresh.error());
                auto done = edit<bool>(
                    e, [&](const Engine &, Graph &g) -> std::expected<bool, std::string> {
                        NodeDef *d = g.node_mut(*node);
                        if (!d)
                            return std::unexpected("no node " + id_text(*node));
                        // hidden attributes (code, size) are not in the text: keep them
                        Attrs attrs = std::move(fresh->attrs);
                        for (const auto k : hidden_attrs) {
                            const auto old = d->attrs.find(std::string(k));
                            if (old != d->attrs.end() && !attrs.contains(std::string(k)))
                                attrs.emplace(std::string(k), old->second);
                        }
                        d->ty = std::move(fresh->ty);
                        d->args = std::move(fresh->args);
                        d->attrs = std::move(attrs);
                        // only a subpatch holds a graph
                        if (d->ty != subpatch::subpatch_type)
                            d->sub.reset();
                        else if (!d->sub)
                            d->sub = std::make_shared<const Graph>();
                        return true;
                    });
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::DeleteNodes>) {
                auto nodes = locals(e, r.nodes);
                if (!nodes)
                    return std::unexpected(nodes.error());
                auto done = edit<bool>(
                    e, [&](const Engine &, Graph &g) -> std::expected<bool, std::string> {
                        for (const NodeId n : *nodes)
                            (void)g.remove_node(n);
                        return true;
                    });
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::MoveNodes>) {
                std::vector<std::pair<NodeId, std::array<float, 2>>> moves;
                for (const auto &[n, pos] : r.moves) {
                    auto l = local(e, n);
                    if (!l)
                        return std::unexpected(l.error());
                    moves.emplace_back(*l, pos);
                }
                auto done = edit<bool>(
                    e, [&](const Engine &, Graph &g) -> std::expected<bool, std::string> {
                        for (const auto &[n, pos] : moves)
                            if (NodeDef *d = g.node_mut(n))
                                d->pos = pos;
                        return true;
                    });
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::Connect> ||
                                 std::same_as<T, req::Disconnect> ||
                                 std::same_as<T, req::Reorder>) {
                auto lf = local_port(e, r.from);
                if (!lf)
                    return std::unexpected(lf.error());
                auto lt = local_port(e, r.to);
                if (!lt)
                    return std::unexpected(lt.error());
                auto done = edit<bool>(
                    e, [&](const Engine &eng, Graph &g) -> std::expected<bool, std::string> {
                        if constexpr (std::same_as<T, req::Connect>) {
                            if (auto ok = eng.check_ports(r.from, r.to); !ok)
                                return std::unexpected(ok.error().message);
                            if (auto c = g.connect(*lf, *lt); !c)
                                return std::unexpected(graph_err(c.error()));
                        } else if constexpr (std::same_as<T, req::Disconnect>) {
                            if (auto ok = g.disconnect(*lf, *lt); !ok)
                                return std::unexpected(graph_err(ok.error()));
                        } else {
                            if (auto ok = g.reorder(*lf, *lt, r.index); !ok)
                                return std::unexpected(graph_err(ok.error()));
                        }
                        return true;
                    });
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::SetAttr>) {
                auto node = local(e, r.node);
                if (!node)
                    return std::unexpected(node.error());
                auto done = edit<bool>(
                    e, [&](const Engine &, Graph &g) -> std::expected<bool, std::string> {
                        NodeDef *d = g.node_mut(*node);
                        if (!d)
                            return std::unexpected("no node " + id_text(*node));
                        if (r.value)
                            d->attrs.insert_or_assign(r.name, *r.value);
                        else
                            d->attrs.erase(r.name);
                        return true;
                    });
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::SetPanels>) {
                // several placements in one edit: one step of undo (X-27)
                std::vector<std::pair<NodeId, std::optional<PanelPlacement>>> items;
                for (const auto &[n, place] : r.items) {
                    auto l = local(e, n);
                    if (!l)
                        return std::unexpected(l.error());
                    items.emplace_back(*l, place);
                }
                if (items.empty())
                    return res::Ok{};
                auto done = edit<bool>(
                    e, [&](const Engine &, Graph &g) -> std::expected<bool, std::string> {
                        for (const auto &[n, place] : items) {
                            NodeDef *d = g.node_mut(n);
                            if (!d)
                                return std::unexpected("no node " + id_text(n));
                            d->panel = place;
                        }
                        return true;
                    });
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::SetPanel>) {
                auto node = local(e, r.node);
                if (!node)
                    return std::unexpected(node.error());
                auto done = edit<bool>(
                    e, [&](const Engine &, Graph &g) -> std::expected<bool, std::string> {
                        NodeDef *d = g.node_mut(*node);
                        if (!d)
                            return std::unexpected("no node " + id_text(*node));
                        d->panel = r.panel;
                        return true;
                    });
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::WidgetInput>) {
                if (!e.takes_ui(r.node))
                    return std::unexpected(id_text(r.node) + " is not a widget");
                e.ui_input(r.node, std::move(r.value));
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::Paste>) {
                auto frag = Patch::from_json_str(r.fragment);
                if (!frag)
                    return std::unexpected(frag.error().message);
                auto ids = edit<std::vector<NodeId>>(
                    e,
                    [&](const Engine &,
                        Graph &g) -> std::expected<std::vector<NodeId>, std::string> {
                        return paste(g, frag->graph, r.offset);
                    });
                if (!ids)
                    return std::unexpected(ids.error());
                res::Pasted out;
                for (const NodeId id : *ids)
                    out.nodes.push_back(visible(e, id));
                return out;
            } else if constexpr (std::same_as<T, req::Copy>) {
                auto text = copy(e, r.nodes);
                if (!text)
                    return std::unexpected(text.error());
                return res::Fragment{std::move(*text)};
            } else if constexpr (std::same_as<T, req::Encapsulate>) {
                auto nodes = locals(e, r.nodes);
                if (!nodes)
                    return std::unexpected(nodes.error());
                auto id = edit<NodeId>(
                    e, [&](const Engine &, Graph &g) -> std::expected<NodeId, std::string> {
                        return subpatch::encapsulate(g, *nodes);
                    });
                if (!id)
                    return std::unexpected(id.error());
                return res::Created{visible(e, *id)};
            } else if constexpr (std::same_as<T, req::EnterSub>) {
                auto lcl = local(e, r.node);
                if (!lcl)
                    return std::unexpected(lcl.error());
                const Graph *g = scoped_graph(e);
                const NodeDef *def = g ? g->node(*lcl) : nullptr;
                if (!def)
                    return std::unexpected("no node " + id_text(r.node));
                if (def->ty != subpatch::subpatch_type || !def->sub)
                    return std::unexpected("`" + def->text() +
                                           "` is not a subpatch (abstractions are files: open the "
                                           "file to edit it)");
                scope_.push_back(r.node);
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::ExitSub>) {
                if (scope_.empty())
                    return std::unexpected("already at the top level");
                scope_.pop_back();
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::Undo>) {
                return undo_redo(e, true);
            } else if constexpr (std::same_as<T, req::Redo>) {
                return undo_redo(e, false);
            } else if constexpr (std::same_as<T, req::New>) {
                report(e.load(Patch{}).problems);
                reset_document(e, std::nullopt);
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::Open>) {
                auto full = resolve(r.path);
                if (!full)
                    return std::unexpected(full.error());
                std::ifstream in(*full, std::ios::binary);
                if (!in)
                    return std::unexpected(r.path + ": No such file or directory (os error 2)");
                std::ostringstream ss;
                ss << in.rdbuf();
                auto patch = Patch::from_json_str(ss.str());
                if (!patch)
                    return std::unexpected(r.path + ": " + patch.error().message);
                report(e.load(std::move(*patch)).problems);
                reset_document(e, r.path);
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::Save>) {
                std::optional<std::string> path = r.path ? r.path : path_;
                if (!path)
                    return std::unexpected("the document has no path yet: use Save As");
                if (fs::path(*path).extension().empty())
                    *path += patch_ext;
                auto full = resolve(*path);
                if (!full)
                    return std::unexpected(full.error());
                PatchMeta meta = e.patch().meta;
                meta.saved_with = config_.engine_version;
                if (meta.name.empty())
                    meta.name = fs::path(*path).stem().string();
                e.set_meta(std::move(meta), e.patch().panel);
                const auto text = e.patch().to_json_string();
                if (!text)
                    return std::unexpected(text.error().message);
                std::error_code ec;
                if (full->has_parent_path())
                    fs::create_directories(full->parent_path(), ec);
                if (ec)
                    return std::unexpected(ec.message());
                std::ofstream out(*full, std::ios::binary | std::ios::trunc);
                out << *text;
                out.close();
                if (!out)
                    return std::unexpected(*path + ": cannot write");
                path_ = std::move(path);
                dirty_ = false;
                publish(e);
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::SendValue>) {
                e.send(r.to, std::move(r.value));
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::ListFiles>) {
                return list_files(r.dir);
            } else if constexpr (std::same_as<T, req::ListChoices>) {
                return res::Choices{r.type, e.registry().choices(r.type)};
            } else if constexpr (std::same_as<T, req::ReadPatch>) {
                return read_patch(r.path);
            } else if constexpr (std::same_as<T, req::ListDir>) {
                return list_dir(r.dir);
            } else if constexpr (std::same_as<T, req::ReadFile>) {
                return read_file(r.path);
            } else if constexpr (std::same_as<T, req::WriteFile>) {
                return write_file(r.path, r.data, r.overwrite);
            } else if constexpr (std::same_as<T, req::MakeDir>) {
                return make_dir(r.path);
            } else if constexpr (std::same_as<T, req::ListPlaces>) {
                return list_places();
            } else if constexpr (std::same_as<T, req::ListPresets>) {
                return preset_names(e);
            } else if constexpr (std::same_as<T, req::StorePreset>) {
                std::string name = r.name;
                while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back())))
                    name.pop_back();
                while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front())))
                    name.erase(name.begin());
                if (name.empty())
                    return std::unexpected("a preset needs a name");
                std::vector<Preset> presets = e.presets();
                Preset p{name, e.preset_values()};
                if (auto it = std::ranges::find(presets, name, &Preset::name); it != presets.end())
                    *it = std::move(p);
                else
                    presets.push_back(std::move(p));
                e.set_presets(std::move(presets));
                dirty_ = true;
                publish(e);
                return preset_names(e);
            } else if constexpr (std::same_as<T, req::RecallPreset>) {
                const auto &presets = e.presets();
                const auto it = std::ranges::find(presets, r.name, &Preset::name);
                if (it == presets.end())
                    return std::unexpected("no preset `" + r.name + "`");
                e.recall(*it);
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::DeletePreset>) {
                std::vector<Preset> presets = e.presets();
                if (std::erase_if(presets, [&](const Preset &p) { return p.name == r.name; }) == 0)
                    return std::unexpected("no preset `" + r.name + "`");
                e.set_presets(std::move(presets));
                dirty_ = true;
                publish(e);
                return preset_names(e);
            } else if constexpr (std::same_as<T, req::ExportData>) {
                auto data = e.export_data(r.node);
                if (!data)
                    return std::unexpected("node " + id_text(r.node) + " has no data to export");
                return res::NodeData{r.node, e.wall_base().ns_since_epoch, std::move(*data)};
            } else if constexpr (std::same_as<T, req::SendAndSet>) {
                // the value to the running node, then its text without making it again (X-36)
                auto node = local(e, r.to.node);
                if (!node)
                    return std::unexpected(node.error());
                auto fresh = def_from_text(r.text);
                if (!fresh)
                    return std::unexpected(fresh.error());
                e.send(r.to, std::move(r.value));
                keep_args_ = {*node};
                auto done = edit<bool>(
                    e, [&](const Engine &, Graph &g) -> std::expected<bool, std::string> {
                        NodeDef *d = g.node_mut(*node);
                        if (!d)
                            return std::unexpected("no node " + id_text(*node));
                        if (fresh->ty != d->ty)
                            return std::unexpected(std::string("the type is not the node's"));
                        Attrs attrs = std::move(fresh->attrs);
                        for (const auto k : hidden_attrs) {
                            const auto old = d->attrs.find(std::string(k));
                            if (old != d->attrs.end() && !attrs.contains(std::string(k)))
                                attrs.emplace(std::string(k), old->second);
                        }
                        d->args = std::move(fresh->args);
                        d->attrs = std::move(attrs);
                        return true;
                    });
                keep_args_.clear();
                if (!done)
                    return std::unexpected(done.error());
                return res::Ok{};
            } else if constexpr (std::same_as<T, req::GetEngineSettings>) {
                if (!config_.settings || !config_.settings->get)
                    return std::unexpected(std::string("this engine has no settings"));
                return config_.settings->get();
            } else if constexpr (std::same_as<T, req::SetEngineSettings>) {
                if (!config_.settings || !config_.settings->set)
                    return std::unexpected(std::string("this engine has no settings"));
                auto done = config_.settings->set(r.settings);
                if (!done)
                    return std::unexpected(done.error());
                if (lsp_) // the next language server started is the one asked for
                    lsp_->set_command(r.settings.lsp_command);
                if (config_.log)
                    config_.log("settings changed by client " + std::to_string(client));
                return *std::move(done);
            } else if constexpr (std::same_as<T, req::LspSend>) {
                if (!lsp_ || !lsp_->available())
                    return std::unexpected(std::string("no language server on the engine"));
                lsp_->send(client, std::move(r.body));
                return res::Ok{};
            } else {
                static_assert(std::same_as<T, req::TakeLock>);
                if (editor_)
                    if (const auto old = clients_.find(*editor_); old != clients_.end())
                        old->second.role = Role::Viewer;
                editor_ = client;
                if (const auto it = clients_.find(client); it != clients_.end())
                    it->second.role = Role::Editor;
                broadcast_lock();
                return res::Ok{};
            }
        },
        req);
}

std::expected<std::string, std::string> Hub::copy(const Engine &e, const std::vector<NodeId> &nodes)
{
    auto ids = locals(e, nodes);
    if (!ids)
        return std::unexpected(ids.error());
    const Graph *src = scoped_graph(e);
    if (!src)
        return std::unexpected("the open subpatch is gone");
    Patch frag;
    for (const NodeId id : *ids)
        if (const NodeDef *d = src->node(id))
            if (auto ok = frag.graph.insert_node(*d); !ok)
                return std::unexpected(ok.error().message());
    for (const Connection &c : src->connections()) {
        if (std::ranges::contains(*ids, c.from.node) && std::ranges::contains(*ids, c.to.node))
            if (auto ok = frag.graph.insert_connection(c); !ok)
                return std::unexpected(ok.error().message());
    }
    auto text = frag.to_json_string();
    if (!text)
        return std::unexpected(text.error().message);
    return *text;
}

std::expected<Response, std::string> Hub::undo_redo(Engine &e, bool undo)
{
    auto &from = undo ? undo_ : redo_;
    auto &to = undo ? redo_ : undo_;
    if (from.empty())
        return std::unexpected(undo ? "nothing to undo" : "nothing to redo");
    Graph target = std::move(from.back());
    from.pop_back();
    to.push_back(e.patch().graph);
    auto problems = e.apply_graph(target);
    dirty_ = true;
    report(std::move(problems));
    // a subpatch that was undone away closes for whoever had it open
    std::vector<std::uint64_t> left;
    for (auto &[id, c] : clients_) {
        const std::size_t keep = valid_depth(e, c.scope);
        if (keep < c.scope.size()) {
            c.scope.resize(keep);
            left.push_back(id);
        }
    }
    scope_.resize(std::min(scope_.size(), valid_depth(e, scope_)));
    for (const std::uint64_t id : left)
        push_snapshot(e, id);
    publish(e);
    return res::Ok{};
}

void Hub::reset_document(Engine &e, std::optional<std::string> path)
{
    scope_.clear();
    path_ = std::move(path);
    dirty_ = false;
    undo_.clear();
    redo_.clear();
    publish_snapshot(e);
}

std::expected<fs::path, std::string> Hub::resolve(const std::string &path) const
{
    // the whole file system (owner, 2026-12-03): an absolute path as it is, a relative one from
    // the root (`--root`, the working directory by default)
    if (path.empty())
        return std::unexpected(std::string("empty path"));
    const fs::path p(path);
    return (p.is_absolute() ? p : config_.root / p).lexically_normal();
}

std::expected<Response, std::string> Hub::read_patch(const std::string &path) const
{
    auto full = resolve(path);
    if (!full)
        return std::unexpected(full.error());
    if (full->extension() != patch_ext)
        return std::unexpected(path + ": not a patch file");
    std::error_code ec;
    const auto size = fs::file_size(*full, ec);
    if (ec)
        return std::unexpected(path + ": " + ec.message());
    if (size > 2 * 1024 * 1024)
        return std::unexpected(path + ": too large for a preview");
    std::ifstream in(*full, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in && !in.eof())
        return std::unexpected(path + ": cannot read");
    return res::PatchText{path, std::move(text)};
}

std::expected<Response, std::string> Hub::read_file(const std::string &path) const
{
    auto full = resolve(path);
    if (!full)
        return std::unexpected(full.error());
    std::error_code ec;
    if (fs::is_directory(*full, ec))
        return std::unexpected(path + ": a folder");
    const auto size = fs::file_size(*full, ec);
    if (ec)
        return std::unexpected(path + ": " + ec.message());
    if (size > req::max_file_bytes)
        return std::unexpected(path + ": larger than " + std::to_string(req::max_file_bytes >> 20) +
                               " MB");
    std::ifstream in(*full, std::ios::binary);
    if (!in)
        return std::unexpected(path + ": cannot open");
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(data.size()));
    if (in.gcount() != static_cast<std::streamsize>(data.size()))
        return std::unexpected(path + ": cannot read");
    return res::FileData{path, std::move(data)};
}

std::expected<Response, std::string> Hub::write_file(const std::string &path,
                                                     const std::vector<std::uint8_t> &data,
                                                     bool overwrite) const
{
    auto full = resolve(path);
    if (!full)
        return std::unexpected(full.error());
    if (data.size() > req::max_file_bytes)
        return std::unexpected(path + ": larger than " + std::to_string(req::max_file_bytes >> 20) +
                               " MB");
    std::error_code ec;
    if (fs::is_directory(*full, ec))
        return std::unexpected(path + ": a folder");
    if (!overwrite && fs::exists(*full, ec))
        return std::unexpected("exists: " + path);
    if (!fs::is_directory(full->parent_path(), ec))
        return std::unexpected(path + ": no folder " + full->parent_path().string());
    // into a file beside it first, then in its place: a failed write leaves the old one
    if (!write_file_atomically(
            *full, std::string_view(reinterpret_cast<const char *>(data.data()), data.size())))
        return std::unexpected(path + ": cannot write");
    return res::Ok{};
}

std::expected<Response, std::string> Hub::make_dir(const std::string &path) const
{
    auto full = resolve(path);
    if (!full)
        return std::unexpected(full.error());
    std::error_code ec;
    if (fs::exists(*full, ec))
        return std::unexpected("exists: " + path);
    if (!fs::is_directory(full->parent_path(), ec))
        return std::unexpected(path + ": no folder " + full->parent_path().string());
    if (!fs::create_directory(*full, ec) || ec)
        return std::unexpected(path + ": " + (ec ? ec.message() : std::string("cannot make")));
    return res::Ok{};
}

std::expected<Response, std::string> Hub::list_places() const
{
    std::error_code ec;
    res::Places out;
    out.root = fs::weakly_canonical(config_.root, ec).string();
    const auto add = [&](const char *section, std::string name, const fs::path &where) {
        std::error_code e2;
        if (!fs::is_directory(where, e2))
            return;
        const std::string path = fs::weakly_canonical(where, e2).string();
        if (e2 ||
            std::ranges::any_of(out.places, [&](const res::Place &p) { return p.path == path; }))
            return;
        out.places.push_back({section, std::move(name), path});
    };
    // home and the file system; the volumes mounted for the user (an embedded system has no
    // Desktop or Documents: none are offered)
    if (const char *home = std::getenv("HOME"); home && *home)
        add("system", "Home", home);
    add("system", "/", "/");
    std::ifstream mounts("/proc/mounts");
    for (std::string line; std::getline(mounts, line);) {
        std::istringstream in(line);
        std::string dev, point;
        in >> dev >> point;
        if (point.starts_with("/media/") || point.starts_with("/run/media/") ||
            point.starts_with("/mnt/"))
            add("volume", fs::path(point).filename().string(), point);
    }
    return out;
}

std::expected<Response, std::string> Hub::list_dir(const std::string &dir) const
{
    auto full = resolve(dir);
    if (!full)
        return std::unexpected(full.error());
    std::error_code ec;
    fs::directory_iterator it(*full, ec);
    if (ec)
        return std::unexpected(dir + ": " + ec.message());
    res::Dir out;
    out.dir = dir;
    for (const fs::directory_entry &ent : it) {
        const std::string name = ent.path().filename().string();
        if (name.starts_with('.'))
            continue;
        std::error_code tec;
        res::DirEntry e;
        e.name = name;
        e.is_dir = ent.is_directory(tec);
        if (!e.is_dir)
            e.size = static_cast<std::uint64_t>(ent.file_size(tec));
        tec.clear();
        const auto t = ent.last_write_time(tec);
        if (!tec)
            e.modified =
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch())
                    .count();
        out.entries.push_back(std::move(e));
    }
    std::ranges::sort(out.entries, [](const res::DirEntry &a, const res::DirEntry &b) {
        return std::pair(!a.is_dir, a.name) < std::pair(!b.is_dir, b.name);
    });
    return out;
}

std::expected<Response, std::string> Hub::list_files(const std::string &dir) const
{
    auto full = resolve(dir);
    if (!full)
        return std::unexpected(full.error());
    std::error_code ec;
    fs::directory_iterator it(*full, ec);
    if (ec)
        return std::unexpected(dir + ": " + ec.message() + " (os error " +
                               std::to_string(ec.value()) + ")");
    res::Files out;
    out.dir = dir;
    for (const fs::directory_entry &ent : it) {
        const std::string name = ent.path().filename().string();
        if (name.starts_with('.'))
            continue;
        std::error_code tec;
        const bool is_dir = ent.symlink_status(tec).type() == fs::file_type::directory;
        if (tec)
            continue;
        if (is_dir || ent.path().extension() == patch_ext)
            out.entries.push_back(FileEntry{name, is_dir});
    }
    std::ranges::sort(out.entries, [](const FileEntry &a, const FileEntry &b) {
        return std::pair(!a.is_dir, a.name) < std::pair(!b.is_dir, b.name);
    });
    return out;
}

} // namespace hy::hub
