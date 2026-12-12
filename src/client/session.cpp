#include "hy/client/session.hpp"

#include <algorithm>
#include <set>

namespace hy::client {

using namespace protocol;

const Value *Session::widget_state(NodeId id, Clock::time_point now) const
{
    if (const auto it = ui_local_.find(id);
        it != ui_local_.end() && now - it->second.second < local_hold)
        return &it->second.first;
    const auto it = ui_states.find(id);
    return it == ui_states.end() ? nullptr : &it->second;
}

float Session::widget_changed_ago(NodeId id, Clock::time_point now) const
{
    const auto it = ui_changed_at_.find(id);
    if (it == ui_changed_at_.end())
        return std::numeric_limits<float>::max();
    return std::chrono::duration<float>(now - it->second).count();
}

bool Session::echo_pending(Clock::time_point now) const
{
    for (const auto &[id, e] : ui_local_)
        if (now - e.second < local_hold + std::chrono::milliseconds(50))
            return true;
    return false;
}

void Session::widget_input(NodeId node, Value value, Clock::time_point now)
{
    ++revision_;
    ++widget_inputs;
    changed_widgets_.insert(node);
    if (!(value == Value::bang()))
        ui_local_.insert_or_assign(node, std::pair{value, now});
    req(req::WidgetInput{node, std::move(value)});
}

PanelPlacement Session::next_free_spot(std::array<float, 2> size) const
{
    float bottom = 0.0f;
    for (const NodeView &n : snapshot.nodes)
        if (n.panel)
            bottom = std::max(bottom, n.panel->pos[1] + n.panel->size[1]);
    for (const auto &[id, p] : reserved_panel)
        bottom = std::max(bottom, p.pos[1] + p.size[1]);
    return PanelPlacement{{20.0f, bottom + 24.0f}, size};
}

bool Session::supports_panel_batch() const noexcept
{
    return doc_for("note") != nullptr;
}

void Session::set_panels(std::vector<std::pair<NodeId, std::optional<PanelPlacement>>> items)
{
    if (items.empty())
        return;
    if (items.size() == 1 || !supports_panel_batch()) {
        for (auto &[node, place] : items)
            req(req::SetPanel{node, place});
        return;
    }
    req(req::SetPanels{std::move(items)});
}

void Session::ask_choices(const std::string &type)
{
    if (supports_panel_batch()) // the same test: only engines of this repository know it
        req(req::ListChoices{type});
}

void Session::ask_dir(const std::string &dir)
{
    if (supports_panel_batch())
        req(req::ListDir{dir});
    else
        request(req::ListFiles{dir}, Pending{Pending::Kind::Files});
}

void Session::lsp_send(std::string body)
{
    if (supports_panel_batch() && !lsp_refused)
        request(req::LspSend{std::move(body)}, Pending{Pending::Kind::Lsp});
}

void Session::send_and_set(PortRef to, Value value, std::string text)
{
    if (supports_panel_batch())
        req(req::SendAndSet{to, std::move(value), std::move(text)});
    else
        req(req::SendValue{to, std::move(value)});
}

bool Session::ask_export(NodeId node)
{
    if (!supports_panel_batch())
        return false;
    exports.erase(node);
    req(req::ExportData{node});
    return true;
}

bool Session::read_file(const std::string &path)
{
    if (!supports_panel_batch())
        return false;
    file_reads.erase(path);
    Pending p{Pending::Kind::FileRead};
    p.path = path;
    request(req::ReadFile{path}, std::move(p));
    return true;
}

bool Session::write_file(const std::string &path, std::vector<std::uint8_t> data, bool overwrite)
{
    if (!supports_panel_batch())
        return false;
    file_writes.erase(path);
    Pending p{Pending::Kind::FileWrite};
    p.path = path;
    request(req::WriteFile{path, std::move(data), overwrite}, std::move(p));
    return true;
}

bool Session::make_dir(const std::string &path)
{
    if (!supports_panel_batch())
        return false;
    dir_makes.erase(path);
    Pending p{Pending::Kind::DirMake};
    p.path = path;
    request(req::MakeDir{path}, std::move(p));
    return true;
}

void Session::ask_engine_settings()
{
    if (supports_panel_batch())
        request(req::GetEngineSettings{}, Pending{Pending::Kind::Settings});
}

void Session::set_engine_settings(const protocol::EngineSettings &s)
{
    if (supports_panel_batch())
        request(req::SetEngineSettings{s}, Pending{Pending::Kind::Settings});
}

void Session::ask_presets()
{
    if (supports_panel_batch())
        req(req::ListPresets{});
}

void Session::store_preset(std::string name)
{
    if (supports_panel_batch())
        req(req::StorePreset{std::move(name)});
}

void Session::recall_preset(std::string name)
{
    if (supports_panel_batch())
        req(req::RecallPreset{std::move(name)});
}

void Session::delete_preset(std::string name)
{
    if (supports_panel_batch())
        req(req::DeletePreset{std::move(name)});
}

void Session::ask_places()
{
    if (supports_panel_batch())
        req(req::ListPlaces{});
}

void Session::ask_patch(const std::string &path)
{
    if (supports_panel_batch() && !patch_texts.contains(path))
        req(req::ReadPatch{path});
}

void Session::place_on_panel(NodeId node, std::array<float, 2> size)
{
    const PanelPlacement place = next_free_spot(size);
    reserved_panel.insert_or_assign(node, place);
    req(req::SetPanel{node, place});
}

void Session::lost()
{
    reconnecting = true;
    role = protocol::Role::Viewer;
}

void Session::reattach(Transport &transport)
{
    transport_ = &transport;
    reconnecting = true;
    welcomed = false;
    // nothing of the old connection is waited for; subscriptions are made again after Welcome
    pending_.clear();
    local_.clear();
    local_before_.clear();
    ui_local_.clear();
    autopatch_.reset();
    subs_.clear();
    sub_ports_.clear();
    ++revision_;
}

void Session::request(Request r, Pending pending)
{
    if (reconnecting) {
        status = std::pair{std::string("not connected: reconnecting…"), Clock::now()};
        return;
    }
    const ReqId id = ++next_req_;
    pending_.insert_or_assign(id, pending);
    if (auto locals = locals_of(r); !locals.empty()) {
        std::vector<Local> before;
        for (const Local &l : locals)
            if (const NodeView *n = snapshot.node(l.node)) {
                Local b{l.node};
                if (l.pos)
                    b.pos = n->pos;
                if (l.size_set) {
                    const auto it = n->attrs.find("size");
                    b.size_set = true;
                    if (it != n->attrs.end())
                        b.size = it->second;
                }
                if (l.panel_set) {
                    b.panel_set = true;
                    b.panel = n->panel;
                }
                before.push_back(std::move(b));
            }
        for (const Local &l : locals)
            apply_local(l);
        local_.insert_or_assign(id, std::move(locals));
        local_before_.insert_or_assign(id, std::move(before));
        ++revision_;
        ++structure_revision_;
    }
    transport_->send(ClientRequest{id, std::move(r)});
}

std::vector<Session::Local> Session::locals_of(const Request &r)
{
    std::vector<Local> out;
    if (const auto *m = std::get_if<req::MoveNodes>(&r)) {
        for (const auto &[node, to] : m->moves)
            out.push_back(Local{node, to});
    } else if (const auto *a = std::get_if<req::SetAttr>(&r); a && a->name == "size" && a->value) {
        out.push_back(Local{a->node, std::nullopt, true, *a->value});
    } else if (const auto *p = std::get_if<req::SetPanel>(&r)) {
        out.push_back(Local{p->node, std::nullopt, false, std::nullopt, true, p->panel});
    } else if (const auto *ps = std::get_if<req::SetPanels>(&r)) {
        for (const auto &[node, place] : ps->items)
            out.push_back(Local{node, std::nullopt, false, std::nullopt, true, place});
    }
    return out;
}

void Session::apply_local(const Local &l)
{
    const auto n =
        std::ranges::find_if(snapshot.nodes, [&](const NodeView &v) { return v.id == l.node; });
    if (n == snapshot.nodes.end())
        return;
    if (l.pos)
        n->pos = *l.pos;
    if (l.size_set) {
        if (l.size)
            n->attrs.insert_or_assign("size", *l.size);
        else
            n->attrs.erase("size");
    }
    if (l.panel_set)
        n->panel = l.panel;
}

void Session::reapply_locals()
{
    for (const auto &[id, locals] : local_) // the oldest first: the newest wins
        for (const Local &l : locals)
            apply_local(l);
}

std::optional<std::string> Session::poll(Clock::time_point now)
{
    struct Autopatch // once the new node is in the snapshot: connect it if it has an inlet
    {
        Session &s;
        ~Autopatch()
        {
            if (!s.autopatch_)
                return;
            const Session::Wiring a = *s.autopatch_;
            const NodeView *n = s.snapshot.node(a.node);
            if (!n)
                return; // not yet
            s.autopatch_.reset();
            const bool in = a.from && !n->ports.inlets.empty() && s.snapshot.node(a.from->node);
            const bool out = a.to && !n->ports.outlets.empty() && s.snapshot.node(a.to->node);
            if (a.unwire && (in || out)) // put into a wire: the old one goes
                s.req(req::Disconnect{a.unwire->first, a.unwire->second});
            if (in)
                s.req(req::Connect{*a.from, PortRef{a.node, 0}});
            if (out)
                s.req(req::Connect{PortRef{a.node, 0}, *a.to});
        }
    } autopatch{*this};
    while (auto ev = transport_->poll()) {
        ++revision_;
        if (const auto *m = std::get_if<ServerMsg>(&*ev);
            !m || !(std::holds_alternative<UiStates>(*m) || std::holds_alternative<Values>(*m) ||
                    std::holds_alternative<UiSeries>(*m)))
            ++structure_revision_;
        if (auto *closed = std::get_if<NetClosed>(&*ev))
            return closed->reason;
        if (auto reason = on_msg(std::move(std::get<ServerMsg>(*ev)), now))
            return reason;
    }
    return std::nullopt;
}

Value apply_series(const Value *held, SeriesUpdate u)
{
    // what the client holds: [[x, y], ...] (any array kind), as UiStates has it
    std::vector<SeriesPoints> have(u.series.size());
    if (!u.reset && held) {
        if (const auto *l = held->get_if<ListPtr>()) {
            for (std::size_t i = 0; i < have.size() && i < (*l)->size(); ++i) {
                const auto *xy = (**l)[i].get_if<ListPtr>();
                if (!xy || (*xy)->size() < 2)
                    continue;
                const auto *x = (**xy)[0].get_if<Array>();
                const auto *y = (**xy)[1].get_if<Array>();
                if (!x || !y)
                    continue;
                const std::size_t n = std::min(x->size(), y->size());
                have[i].x.resize(n);
                have[i].y.resize(n);
                for (std::size_t k = 0; k < n; ++k) {
                    have[i].x[k] = x->get_f64(k).value_or(0);
                    have[i].y[k] = y->get_f64(k).value_or(0);
                }
            }
        }
    }
    std::vector<Value> out;
    out.reserve(u.series.size());
    for (std::size_t i = 0; i < u.series.size(); ++i) {
        SeriesPoints &h = have[i];
        SeriesPoints &add = u.series[i];
        const std::size_t n = std::min(add.x.size(), add.y.size());
        // a frame may repeat points of a state already held: what is older than it is dropped
        std::size_t from = 0;
        if (!h.x.empty())
            while (from < n && add.x[from] < h.x.back())
                ++from;
        h.x.insert(h.x.end(), add.x.begin() + static_cast<std::ptrdiff_t>(from),
                   add.x.begin() + static_cast<std::ptrdiff_t>(n));
        h.y.insert(h.y.end(), add.y.begin() + static_cast<std::ptrdiff_t>(from),
                   add.y.begin() + static_cast<std::ptrdiff_t>(n));
        const auto keep = std::ranges::lower_bound(h.x, u.keep_from) - h.x.begin();
        h.x.erase(h.x.begin(), h.x.begin() + keep);
        h.y.erase(h.y.begin(), h.y.begin() + keep);
        out.push_back(Value::list(
            {Value::array(Array::f64(std::move(h.x))), Value::array(Array::f64(std::move(h.y)))}));
    }
    return Value::list(std::move(out));
}

void Session::log(std::optional<NodeId> node, std::string text, bool error)
{
    if (logs.size() >= max_log_lines)
        logs.pop_front();
    logs.push_back(LogLine{node, std::move(text), error});
}

std::optional<std::string> Session::on_msg(ServerMsg m, Clock::time_point now)
{
    return std::visit(
        [&](auto &msg) -> std::optional<std::string> {
            using T = std::decay_t<decltype(msg)>;
            if constexpr (std::same_as<T, Welcome>) {
                welcomed = true;
                reconnecting = false;
                if (engine_session != 0 && msg.session != engine_session)
                    ++engine_restarts;
                engine_session = msg.session;
                values.clear();
                presets.reset();
                engine_version = std::move(msg.engine_version);
                role = msg.role;
                editor = std::move(msg.editor);
                node_types = std::move(msg.node_types);
                snapshot = std::move(msg.snapshot);
                viewers_control = msg.viewers_control;
                ui_states.clear();
                for (auto &[id, v] : msg.ui_states)
                    ui_states.insert_or_assign(id, std::move(v));
            } else if constexpr (std::same_as<T, Rejected>) {
                rejected = true;
                return std::move(msg.reason);
            } else if constexpr (std::same_as<T, Reply>) {
                on_reply(msg.id, std::move(msg.result), now);
            } else if constexpr (std::same_as<T, Snapshot>) {
                // The engine dropped our subscriptions; they are re-made on the next frame.
                subs_.clear();
                sub_ports_.clear();
                values.clear();
                ui_states.clear();
                ui_local_.clear();
                reserved_panel.clear();
                presets.reset(); // another document maybe: asked again when needed
                snapshot = std::move(msg);
                reapply_locals();
            } else if constexpr (std::same_as<T, Diff>) {
                std::erase_if(values, [&](const auto &kv) {
                    return std::ranges::contains(msg.removed, kv.first.node);
                });
                snapshot.apply(std::move(msg));
                reapply_locals(); // what the engine has not answered yet stays where it was put
                std::erase_if(reserved_panel, [&](const auto &kv) {
                    const NodeView *n = snapshot.node(kv.first);
                    return !(n && !n->panel);
                });
            } else if constexpr (std::same_as<T, Values>) {
                for (auto &[sub, v] : msg.items)
                    if (const auto it = sub_ports_.find(sub); it != sub_ports_.end())
                        values.insert_or_assign(it->second, std::move(v));
            } else if constexpr (std::same_as<T, Log>) {
                log(msg.node, std::move(msg.text), false);
            } else if constexpr (std::same_as<T, NodeStatus>) {
                const auto n = std::ranges::find_if(
                    snapshot.nodes, [&](const NodeView &v) { return v.id == msg.node; });
                if (n != snapshot.nodes.end())
                    n->error = msg.error;
                if (msg.error)
                    log(msg.node, std::move(*msg.error), true);
            } else if constexpr (std::same_as<T, NodeTypes>) {
                node_types = std::move(msg.items);
            } else if constexpr (std::same_as<T, NodeInfo>) {
                const auto n = std::ranges::find_if(
                    snapshot.nodes, [&](const NodeView &v) { return v.id == msg.node; });
                if (n != snapshot.nodes.end())
                    n->status = std::move(msg.status);
            } else if constexpr (std::same_as<T, LspMessage>) {
                lsp_in.push_back(std::move(msg.body));
            } else if constexpr (std::same_as<T, UiSeries>) {
                for (SeriesUpdate &u : msg.items) {
                    const auto it = ui_states.find(u.node);
                    Value v =
                        apply_series(it == ui_states.end() ? nullptr : &it->second, std::move(u));
                    ui_changed_at_.insert_or_assign(u.node, now);
                    changed_widgets_.insert(u.node);
                    ui_states.insert_or_assign(u.node, std::move(v));
                }
            } else if constexpr (std::same_as<T, Packed>) {
                // unpacked by the transport; one that reaches here is not understood
            } else if constexpr (std::same_as<T, UiStates>) {
                for (auto &[id, v] : msg.items) {
                    const auto it = ui_states.find(id);
                    if (it == ui_states.end() || !(it->second == v)) {
                        ui_changed_at_.insert_or_assign(id, now);
                        changed_widgets_.insert(id);
                    }
                    ui_states.insert_or_assign(id, std::move(v));
                }
            } else {
                static_assert(std::same_as<T, Lock>);
                editor = std::move(msg.editor);
                role = msg.you;
            }
            return std::nullopt;
        },
        m);
}

void Session::on_reply(ReqId id, Response result, Clock::time_point now)
{
    Pending pending;
    if (const auto it = pending_.find(id); it != pending_.end()) {
        pending = it->second;
        pending_.erase(it);
    }
    if (const auto it = local_.find(id); it != local_.end()) {
        local_.erase(it);
        auto before = std::move(local_before_[id]);
        local_before_.erase(id);
        if (std::holds_alternative<res::Error>(result)) { // refused: the engine's comes back
            for (const Local &b : before)
                apply_local(b);
            reapply_locals();
        }
    }
    if (auto *e = std::get_if<res::Error>(&result); e && pending.kind == Pending::Kind::Lsp) {
        lsp_refused = true; // no language server there: the editor starts one of its own
        return;
    }
    if (auto *e = std::get_if<res::Error>(&result); e && pending.kind == Pending::Kind::Settings) {
        log(std::nullopt, "engine settings: " + e->message, true);
        engine_settings_error = std::move(e->message);
        return;
    }
    if (pending.kind == Pending::Kind::FileRead) { // the file tools wait for it there
        if (auto *e = std::get_if<res::Error>(&result))
            file_reads.insert_or_assign(pending.path, std::move(e->message));
        else if (auto *fd = std::get_if<res::FileData>(&result))
            file_reads.insert_or_assign(pending.path, std::move(fd->data));
        return;
    }
    if (pending.kind == Pending::Kind::FileWrite) {
        auto *e = std::get_if<res::Error>(&result);
        file_writes.insert_or_assign(pending.path, e ? std::move(e->message) : std::string());
        return;
    }
    if (pending.kind == Pending::Kind::DirMake) {
        auto *e = std::get_if<res::Error>(&result);
        dir_makes.insert_or_assign(pending.path, e ? std::move(e->message) : std::string());
        return;
    }
    if (auto *e = std::get_if<res::Error>(&result)) {
        log(std::nullopt, e->message, true);
        status = std::pair{std::move(e->message), now};
    } else if (const auto *c = std::get_if<res::Created>(&result)) {
        if (pending.kind == Pending::Kind::Select) {
            select = std::vector<NodeId>{c->node};
            if (pending.connect_from || pending.connect_to)
                autopatch_ =
                    Wiring{pending.connect_from, c->node, pending.connect_to, pending.unwire};
        } else if (pending.kind == Pending::Kind::OnPanel) {
            select = std::vector<NodeId>{c->node};
            place_on_panel(c->node, pending.size);
        } else if (pending.kind == Pending::Kind::NoteOnPanel) {
            select = std::vector<NodeId>{c->node};
            const PanelPlacement place{pending.pos, pending.size};
            reserved_panel.insert_or_assign(c->node, place);
            req(req::SetPanel{c->node, place});
            new_note = c->node;
        }
    } else if (auto *p = std::get_if<res::Pasted>(&result)) {
        select = std::move(p->nodes);
    } else if (auto *f = std::get_if<res::Fragment>(&result)) {
        if (pending.kind == Pending::Kind::Duplicate)
            request(req::Paste{std::move(f->json), {20.0f, 20.0f}}, Pending{Pending::Kind::Select});
        else {
            clipboard = std::move(f->json);
            ++clipboard_serial;
        }
    } else if (auto *fs = std::get_if<res::Files>(&result)) {
        listings.insert_or_assign(fs->dir, fs->entries);
        files = std::pair{std::move(fs->dir), std::move(fs->entries)};
    } else if (auto *pl = std::get_if<res::Places>(&result)) {
        places = std::move(*pl);
    } else if (auto *nd = std::get_if<res::NodeData>(&result)) {
        const NodeId node = nd->node;
        exports.insert_or_assign(node, std::move(*nd));
    } else if (auto *es = std::get_if<res::EngineSettings>(&result)) {
        engine_settings = std::move(*es);
        engine_settings_error.reset();
    } else if (auto *d = std::get_if<res::Dir>(&result)) {
        dirs.insert_or_assign(std::move(d->dir), std::move(d->entries));
    } else if (auto *pt = std::get_if<res::PatchText>(&result)) {
        patch_texts.insert_or_assign(std::move(pt->path), std::move(pt->json));
    } else if (auto *ch = std::get_if<res::Choices>(&result)) {
        choices.insert_or_assign(std::move(ch->type), std::move(ch->params));
    } else if (auto *pr = std::get_if<res::Presets>(&result)) {
        presets = std::move(pr->names);
    }
}

void Session::want_values(const std::vector<PortRef> &want)
{
    if (reconnecting || !welcomed)
        return; // made after the next Welcome
    const std::set<PortRef> want_set(want.begin(), want.end());
    std::vector<PortRef> stale;
    for (const auto &[p, sub] : subs_)
        if (!want_set.contains(p))
            stale.push_back(p);
    for (const PortRef &p : stale) {
        const SubId sub = subs_.at(p);
        subs_.erase(p);
        sub_ports_.erase(sub);
        values.erase(p);
        transport_->send(Unsubscribe{sub});
    }
    for (const PortRef &p : want) {
        if (subs_.contains(p))
            continue;
        const SubId sub = ++next_sub_;
        subs_[p] = sub;
        sub_ports_[sub] = p;
        transport_->send(Subscribe{sub, p, sub_rate_hz});
    }
}

const NodeDoc *Session::doc_for(const std::string &type) const
{
    const auto it = std::ranges::find_if(node_types, [&](const NodeDoc &d) {
        return d.name == type || std::ranges::contains(d.aliases, type);
    });
    return it == node_types.end() ? nullptr : &*it;
}

} // namespace hy::client
