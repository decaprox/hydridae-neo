// The scenarios of rust:crates/hy-server/tests/server.rs on the hub alone: a client is a sink, the
// engine runs on a virtual clock (no sockets; the same scenarios over the network are in the server
// tests, M4-04).
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>

#include <unistd.h>

#include "catch_amalgamated.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::hub;
using namespace hy::protocol;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}
PortRef p(NodeId n, std::uint16_t port)
{
    return PortRef{n, port};
}

struct Fixture;

/// A client as the editor sees it: a snapshot kept up to date by diffs, plus the other messages.
struct Cl
{
    std::uint64_t id = 0;
    std::shared_ptr<std::vector<ServerMsg>> raw = std::make_shared<std::vector<ServerMsg>>();
    Snapshot snapshot;
    Role role = Role::Viewer;
    std::vector<ServerMsg> inbox;
    ReqId next_id = 0;
    Fixture *fix = nullptr;

    void absorb()
    {
        for (ServerMsg &m : std::exchange(*raw, {})) {
            if (auto *d = std::get_if<Diff>(&m))
                snapshot.apply(*d);
            else if (auto *s = std::get_if<Snapshot>(&m))
                snapshot = *s;
            else if (auto *l = std::get_if<Lock>(&m))
                role = l->you;
            else if (auto *w = std::get_if<Welcome>(&m)) {
                snapshot = w->snapshot;
                role = w->role;
                inbox.push_back(std::move(m));
            } else
                inbox.push_back(std::move(m));
        }
    }
    Response req(Request r);
    NodeId create(const std::string &text)
    {
        const auto resp = req(req::CreateNode{text, {0, 0}});
        const auto *c = std::get_if<res::Created>(&resp);
        REQUIRE(c != nullptr);
        return c->node;
    }
    template <class Pred>
    std::optional<ServerMsg> take(Pred pred)
    {
        absorb();
        for (auto it = inbox.begin(); it != inbox.end(); ++it)
            if (pred(*it)) {
                ServerMsg m = std::move(*it);
                inbox.erase(it);
                return m;
            }
        return std::nullopt;
    }
};

struct Fixture
{
    fs::path root;
    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    Hub hub;
    std::uint64_t next_client = 0;
    Hub::Clock::time_point now = Hub::Clock::now();

    static fs::path make_root()
    {
        static int n = 0;
        const fs::path dir =
            fs::temp_directory_path() /
            ("hy-hub-test-" + std::to_string(::getpid()) + "-" + std::to_string(n++));
        fs::remove_all(dir);
        fs::create_directories(dir);
        return dir;
    }
    explicit Fixture(bool viewers_control = false, fs::path r = make_root(),
                     const std::function<void(HubConfig &)> &tweak = {})
        : root(std::move(r))
        , hub(config(root, viewers_control, tweak), engine)
    {}
    static HubConfig config(const fs::path &root, bool viewers_control,
                            const std::function<void(HubConfig &)> &tweak)
    {
        HubConfig c{root, "test", viewers_control};
        if (tweak)
            tweak(c);
        return c;
    }
    ~Fixture() { fs::remove_all(root); }

    Cl join(Role role)
    {
        Cl c;
        c.id = ++next_client;
        c.fix = this;
        auto raw = c.raw;
        hub.join(engine, c.id, Hello{protocol_version, "test", std::nullopt, role},
                 [raw](ServerMsg m) { raw->push_back(std::move(m)); });
        c.absorb();
        return c;
    }
    /// Engine events and rate-limited streams, as the server's ticker does; `advance` moves both
    /// the engine's and the hub's clocks.
    void tick(std::chrono::milliseconds advance = 0ms)
    {
        if (advance.count() > 0)
            engine.advance(advance);
        now += advance;
        hub.on_events(engine.drain_events());
        hub.flush(engine, now);
    }
};

Response Cl::req(Request r)
{
    const ReqId rid = ++next_id;
    fix->hub.handle(fix->engine, id, ClientRequest{rid, std::move(r)});
    fix->hub.on_events(fix->engine.drain_events());
    std::optional<Response> out;
    for (ServerMsg &m : std::exchange(*raw, {})) {
        if (auto *reply = std::get_if<Reply>(&m); reply && reply->id == rid)
            out = std::move(reply->result);
        else
            raw->push_back(std::move(m));
    }
    absorb();
    REQUIRE(out.has_value());
    return *out;
}

bool is_error(const Response &r, std::string_view part)
{
    const auto *e = std::get_if<res::Error>(&r);
    return e && e->message.contains(part);
}

} // namespace

TEST_CASE("SetPanels places several nodes in one edit: one step of undo (X-27)", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId s1 = a.create("slider");
    const NodeId s2 = a.create("knob");
    const NodeId s3 = a.create("toggle");
    const PanelPlacement p1{{10, 10}, {100, 20}}, p2{{20, 50}, {60, 60}}, p3{{30, 130}, {24, 24}};
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::SetPanels{{{s1, p1}, {s2, p2}, {s3, p3}}})));
    REQUIRE(a.snapshot.node(s1)->panel == p1);
    REQUIRE(a.snapshot.node(s2)->panel == p2);
    REQUIRE(a.snapshot.node(s3)->panel == p3);
    // one undo takes all three off the panel again; one redo puts them back
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Undo{})));
    for (const NodeId id : {s1, s2, s3})
        REQUIRE_FALSE(a.snapshot.node(id)->panel.has_value());
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Redo{})));
    REQUIRE(a.snapshot.node(s2)->panel == p2);
    // moving two of them and taking one off, in one request; the third stays where it was
    const PanelPlacement q1{{110, 10}, {100, 20}}, q2{{20, 150}, {60, 60}};
    REQUIRE(std::holds_alternative<res::Ok>(
        a.req(req::SetPanels{{{s1, q1}, {s2, q2}, {s3, std::nullopt}}})));
    REQUIRE(a.snapshot.node(s1)->panel == q1);
    REQUIRE(a.snapshot.node(s2)->panel == q2);
    REQUIRE_FALSE(a.snapshot.node(s3)->panel.has_value());
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Undo{})));
    REQUIRE(a.snapshot.node(s1)->panel == p1);
    REQUIRE(a.snapshot.node(s3)->panel == p3);
    // an unknown node: an error, and nothing is changed (not even the nodes before it), no undo
    const bool could_undo = a.snapshot.doc.can_undo;
    REQUIRE(is_error(a.req(req::SetPanels{{{s1, q1}, {NodeId{999}, q2}}}), "no node"));
    REQUIRE(a.snapshot.node(s1)->panel == p1);
    REQUIRE(a.snapshot.doc.can_undo == could_undo);
    // an empty list is Ok and leaves no step of undo
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::SetPanels{})));
    // a viewer cannot place
    Cl v = fx.join(Role::Viewer);
    REQUIRE(is_error(v.req(req::SetPanels{{{s1, q1}}}), "read-only"));
}

TEST_CASE("edit, sync, subscribe, undo", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    Cl b = fx.join(Role::Editor);
    REQUIRE(a.role == Role::Editor);
    REQUIRE(b.role == Role::Viewer); // only one editor

    const NodeId m = a.create("metro 10 @autostart");
    const NodeId c = a.create("counter");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Connect{p(m, 0), p(c, 0)})));
    REQUIRE(a.snapshot.nodes.size() == 2);
    REQUIRE(a.snapshot.connections.size() == 1);
    REQUIRE(a.snapshot.doc.dirty);
    REQUIRE(a.snapshot.doc.can_undo);

    // the viewer receives the same diffs and cannot edit
    REQUIRE(is_error(b.req(req::CreateNode{"print", {0, 0}}), "read-only"));
    REQUIRE(b.snapshot.nodes == a.snapshot.nodes);
    REQUIRE(b.snapshot.connections == a.snapshot.connections);

    // live values from the counter, rate limited to 20 Hz
    fx.hub.handle(fx.engine, b.id, Subscribe{1, p(c, 0), 20.0f});
    std::vector<std::int64_t> seen;
    for (int step = 0; step < 12; ++step) {
        fx.tick(25ms);
        b.absorb();
        while (auto msg =
                   b.take([](const ServerMsg &x) { return std::holds_alternative<Values>(x); }))
            for (const auto &[sub, v] : std::get<Values>(*msg).items)
                if (const auto n = v.as_i64())
                    seen.push_back(*n);
    }
    REQUIRE(seen.size() >= 3);
    for (std::size_t i = 1; i < seen.size(); ++i)
        REQUIRE(seen[i] > seen[i - 1]);
    REQUIRE(seen[2] - seen[0] >= 4); // coalesced: about 5 steps of the counter between values

    // bad edits are errors, not crashes
    REQUIRE(std::holds_alternative<res::Error>(a.req(req::Connect{p(m, 5), p(c, 0)})));

    // retype keeps the id; undo restores; redo repeats
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::SetText{c, "counter 0 3"})));
    REQUIRE(a.snapshot.node(c)->text == "counter 0 3");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Undo{})));
    REQUIRE(a.snapshot.node(c)->text == "counter");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Redo{})));
    REQUIRE(a.snapshot.node(c)->text == "counter 0 3");
    REQUIRE(is_error(a.req(req::Redo{}), "nothing to redo"));

    // copy / paste
    const auto frag = a.req(req::Copy{{m, c}});
    REQUIRE(std::holds_alternative<res::Fragment>(frag));
    const auto pasted = a.req(req::Paste{std::get<res::Fragment>(frag).json, {20, 20}});
    REQUIRE(std::get<res::Pasted>(pasted).nodes.size() == 2);
    REQUIRE(a.snapshot.nodes.size() == 4);
    REQUIRE(a.snapshot.connections.size() == 2);

    // save, new, open
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Save{"sub/demo"})));
    REQUIRE(fs::exists(fx.root / "sub/demo.hyp"));
    REQUIRE(a.snapshot.doc.path == "sub/demo.hyp");
    REQUIRE_FALSE(a.snapshot.doc.dirty);
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::New{})));
    REQUIRE(a.snapshot.nodes.empty());
    const auto files = a.req(req::ListFiles{"sub"});
    REQUIRE(std::get<res::Files>(files).entries.at(0).name == "demo.hyp");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Open{"sub/demo.hyp"})));
    REQUIRE(a.snapshot.nodes.size() == 4);
    // the whole file system is open (owner, 2026-12-03): an absolute path, `..`
    REQUIRE(
        std::holds_alternative<res::Ok>(a.req(req::Open{(fx.root / "sub" / "demo.hyp").string()})));
    REQUIRE(a.snapshot.nodes.size() == 4);
    REQUIRE(std::holds_alternative<res::Files>(a.req(req::ListFiles{".."})));
    REQUIRE(is_error(a.req(req::Open{"/no/such/file.hyp"}), "/no/such/file.hyp"));

    // the viewer takes the lock
    REQUIRE(std::holds_alternative<res::Ok>(b.req(req::TakeLock{})));
    REQUIRE(b.role == Role::Editor);
    a.absorb();
    REQUIRE(a.role == Role::Viewer);
}

TEST_CASE("logs and node errors reach the clients", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId pr = a.create("print hi");
    a.req(req::SendValue{p(pr, 0), I(5)});
    fx.tick();
    const auto m = a.take([](const ServerMsg &x) { return std::holds_alternative<Log>(x); });
    REQUIRE(m.has_value());
    REQUIRE(std::get<Log>(*m).text == "hi: 5");

    const NodeId bad = a.create("nosuchnode 1");
    REQUIRE(a.snapshot.node(bad)->error.has_value());
}

TEST_CASE("an unknown outlet cannot be subscribed to", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId pr = a.create("print");
    fx.hub.handle(fx.engine, a.id, Subscribe{1, p(pr, 3), 10.0f});
    const auto m = a.take([](const ServerMsg &x) { return std::holds_alternative<Log>(x); });
    REQUIRE(m.has_value());
    REQUIRE(std::get<Log>(*m).text.starts_with("cannot subscribe: no outlet"));
}

TEST_CASE("widgets: state, input, attributes, panel", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    Cl b = fx.join(Role::Viewer);
    const NodeId s = a.create("slider @max 10");
    REQUIRE(a.snapshot.node(s)->widget == "slider");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::WidgetInput{s, F(4.0)})));
    fx.tick(40ms);
    const auto st = b.take([&](const ServerMsg &x) {
        const auto *u = std::get_if<UiStates>(&x);
        return u && std::ranges::any_of(u->items, [&](const auto &it) {
                   return it.first == s && it.second == F(4.0);
               });
    });
    REQUIRE(st.has_value());
    // viewers cannot operate widgets without viewers_control
    REQUIRE(is_error(b.req(req::WidgetInput{s, F(1.0)}), "read-only"));
    // a presentation attribute and the panel placement keep the value
    REQUIRE(
        std::holds_alternative<res::Ok>(a.req(req::SetAttr{s, "label", Value::symbol("volts")})));
    const PanelPlacement place{{10, 10}, {150, 30}};
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::SetPanel{s, place})));
    const NodeView *n = a.snapshot.node(s);
    REQUIRE(n->attrs.at("label") == Value::symbol("volts"));
    REQUIRE(n->panel == place);
    REQUIRE(is_error(a.req(req::WidgetInput{NodeId{999}, F(1.0)}), "is not a widget"));
    // a new client gets the current state in Welcome
    Cl c = fx.join(Role::Viewer);
    const auto w = c.take([](const ServerMsg &x) { return std::holds_alternative<Welcome>(x); });
    REQUIRE(w.has_value());
    const auto &states = std::get<Welcome>(*w).ui_states;
    REQUIRE(std::ranges::contains(states, std::pair<NodeId, Value>{s, F(4.0)}));
}

TEST_CASE("viewers may operate widgets with viewers_control", "[hub]")
{
    Fixture fx(true);
    Cl a = fx.join(Role::Editor);
    Cl b = fx.join(Role::Viewer);
    const NodeId s = a.create("slider");
    REQUIRE(std::holds_alternative<res::Ok>(b.req(req::WidgetInput{s, F(0.5)})));
    REQUIRE(is_error(b.req(req::DeleteNodes{{s}}), "read-only"));
}

TEST_CASE("a subpatch is opened, edited and closed", "[hub][subpatch]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    Cl b = fx.join(Role::Viewer);
    const NodeId sp = a.create("p adder");
    REQUIRE(a.snapshot.scope.empty());
    REQUIRE(a.snapshot.node(sp)->ports.inlets.empty());
    // enter: the editor sees the inside, an empty graph
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::EnterSub{sp})));
    REQUIRE(a.snapshot.scope.size() == 1);
    REQUIRE(a.snapshot.scope[0].node == sp);
    REQUIRE(a.snapshot.scope[0].name == "adder");
    REQUIRE(a.snapshot.nodes.empty());
    // the viewer's own view did not change: still the top level, with the subpatch node
    b.absorb();
    REQUIRE(b.snapshot.scope.empty());
    REQUIRE(b.snapshot.node(sp) != nullptr);
    // build inlet -> + 10 -> outlet inside
    const NodeId i = a.create("inlet");
    const NodeId plus = a.create("+ 10");
    const NodeId o = a.create("outlet");
    for (const auto &[from, to] : {std::pair{i, plus}, std::pair{plus, o}})
        REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Connect{p(from, 0), p(to, 0)})));
    REQUIRE(a.snapshot.nodes.size() == 3);
    REQUIRE(a.snapshot.connections.size() == 2);
    REQUIRE(i.v >= 0x8000'0000u); // inside ids are engine ids, above the document's
    REQUIRE(a.snapshot.node(plus)->ports.inlets.size() == 2); // ports of the running node
    // inside edits: move, set text, delete
    REQUIRE(std::holds_alternative<res::Ok>(
        a.req(req::MoveNodes{{{plus, std::array<float, 2>{50, 60}}}})));
    REQUIRE(a.snapshot.node(plus)->pos == std::array<float, 2>{50, 60});
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::SetText{plus, "+ 100"})));
    REQUIRE(a.snapshot.node(plus)->text == "+ 100");
    const NodeId junk = a.create("print");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::DeleteNodes{{junk}})));
    REQUIRE(a.snapshot.node(junk) == nullptr);
    // a node of the outer graph is not reachable from inside
    REQUIRE(is_error(a.req(req::DeleteNodes{{sp}}), "not in the open graph"));
    // leave: the subpatch now has the ports of what is inside
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::ExitSub{})));
    REQUIRE(a.snapshot.scope.empty());
    const NodeView *node = a.snapshot.node(sp);
    REQUIRE(node->ports.inlets.size() == 1);
    REQUIRE(node->ports.outlets.size() == 1);
    REQUIRE(is_error(a.req(req::ExitSub{}), "top level"));
    // and it works: a value through the subpatch, seen by a subscriber on its outlet
    fx.hub.handle(fx.engine, b.id, Subscribe{1, p(sp, 0), 100.0f});
    a.req(req::SendValue{p(sp, 0), I(1)});
    fx.tick(20ms);
    bool got = false;
    while (auto m = b.take([](const ServerMsg &x) { return std::holds_alternative<Values>(x); }))
        for (const auto &[sub, v] : std::get<Values>(*m).items)
            got = got || v.as_f64() == 101.0;
    REQUIRE(got);
}

TEST_CASE("only embedded subpatches can be opened", "[hub][subpatch]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId plain = a.create("print");
    REQUIRE(is_error(a.req(req::EnterSub{plain}), "not a subpatch"));
    // viewers do not navigate for everybody
    Cl v = fx.join(Role::Viewer);
    REQUIRE(is_error(v.req(req::ExitSub{}), "read-only"));
}

TEST_CASE("encapsulating a selection makes a working subpatch", "[hub][subpatch]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId src = a.create("float 5");
    const NodeId plus = a.create("+ 10");
    const NodeId sink = a.create("float");
    for (const auto &[from, to] : {std::pair{src, plus}, std::pair{plus, sink}})
        a.req(req::Connect{p(from, 0), p(to, 0)});
    const auto resp = a.req(req::Encapsulate{{plus}});
    REQUIRE(std::holds_alternative<res::Created>(resp));
    const NodeId sp = std::get<res::Created>(resp).node;
    REQUIRE(a.snapshot.nodes.size() == 3); // float, float and the subpatch
    REQUIRE(a.snapshot.node(plus) == nullptr);
    const NodeView *node = a.snapshot.node(sp);
    REQUIRE(node->ty == "p");
    REQUIRE(node->ports.inlets.size() == 1);
    REQUIRE(node->ports.outlets.size() == 1);
    std::vector<std::pair<PortRef, PortRef>> conns;
    for (const Connection &c : a.snapshot.connections)
        conns.emplace_back(c.from, c.to);
    REQUIRE(std::ranges::contains(conns, std::pair{p(src, 0), p(sp, 0)}));
    REQUIRE(std::ranges::contains(conns, std::pair{p(sp, 0), p(sink, 0)}));
    // inside there is the moved node plus the new inlet and outlet
    a.req(req::EnterSub{sp});
    std::vector<std::string> inside;
    for (const NodeView &n : a.snapshot.nodes)
        inside.push_back(n.ty);
    REQUIRE(inside.size() == 3);
    REQUIRE(std::ranges::contains(inside, "inlet"));
    REQUIRE(std::ranges::contains(inside, "outlet"));
    REQUIRE(std::ranges::contains(inside, "+"));
    a.req(req::ExitSub{});
    // undoing the encapsulation brings the original nodes back
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Undo{})));
    REQUIRE(a.snapshot.node(plus) != nullptr);
    REQUIRE(a.snapshot.node(sp) == nullptr);
    // nothing selected is an error
    REQUIRE(is_error(a.req(req::Encapsulate{{}}), "nothing"));
}

TEST_CASE("undoing the creation of the open subpatch leaves it", "[hub][subpatch]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId sp = a.create("p");
    a.req(req::EnterSub{sp});
    REQUIRE(a.snapshot.scope.size() == 1);
    // undo (the history is the document's): the subpatch is gone, so is the scope
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Undo{})));
    REQUIRE(a.snapshot.scope.empty());
    REQUIRE(a.snapshot.nodes.empty());
}

TEST_CASE("copy and paste work inside a subpatch and the file keeps it", "[hub][subpatch]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId sp = a.create("p keep");
    a.req(req::EnterSub{sp});
    const NodeId i = a.create("inlet");
    const NodeId m = a.create("metro 100");
    a.req(req::Connect{p(i, 0), p(m, 0)});
    const auto frag = a.req(req::Copy{{i, m}});
    REQUIRE(std::holds_alternative<res::Fragment>(frag));
    const auto pasted = a.req(req::Paste{std::get<res::Fragment>(frag).json, {0, 100}});
    REQUIRE(std::holds_alternative<res::Pasted>(pasted));
    const auto &ids = std::get<res::Pasted>(pasted).nodes;
    REQUIRE(ids.size() == 2);
    for (const NodeId id : ids)
        REQUIRE(a.snapshot.node(id) != nullptr); // ids are those clients see
    REQUIRE(a.snapshot.nodes.size() == 4);
    a.req(req::ExitSub{});
    // saved and reopened: the subpatch is in the file
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Save{"nested.hyp"})));
    std::ifstream in(fx.root / "nested.hyp");
    std::stringstream text;
    text << in.rdbuf();
    REQUIRE(text.str().contains("\"patch\""));
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::New{})));
    REQUIRE(a.snapshot.nodes.empty());
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Open{"nested.hyp"})));
    const auto sub =
        std::ranges::find_if(a.snapshot.nodes, [](const NodeView &n) { return n.ty == "p"; });
    REQUIRE(sub != a.snapshot.nodes.end());
    REQUIRE(sub->ports.inlets.size() == 2); // both inlets are there after reopening
}

TEST_CASE("clients look at different graphs of the same document", "[hub][subpatch]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    Cl dash = fx.join(Role::Viewer);
    const NodeId sp = a.create("p lab");
    const NodeId top_level = a.create("slider");
    a.req(req::EnterSub{sp});
    const NodeId inner = a.create("inlet");
    // the editor is inside; the dashboard keeps showing the top level, updated by diffs (the node's
    // ports change as the inlet appears inside)
    dash.absorb();
    REQUIRE(dash.snapshot.node(sp)->ports.inlets.size() == 1);
    REQUIRE(dash.snapshot.scope.empty());
    REQUIRE(dash.snapshot.node(top_level) != nullptr);
    REQUIRE(dash.snapshot.node(inner) == nullptr); // the inside is not on the dashboard
    REQUIRE(a.snapshot.node(inner) != nullptr);
    REQUIRE(a.snapshot.node(top_level) == nullptr);
    // a client that joins later starts at the top level, whatever the editor has open
    Cl c = fx.join(Role::Viewer);
    REQUIRE(c.snapshot.scope.empty());
    REQUIRE(c.snapshot.node(top_level) != nullptr);
    // a new document takes everybody back to the top
    a.req(req::New{});
    REQUIRE(a.snapshot.scope.empty());
}

TEST_CASE("the edit lock follows the client", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    Cl b = fx.join(Role::Editor);
    fx.hub.leave(fx.engine, a.id);
    b.absorb();
    REQUIRE(b.role == Role::Viewer); // the lock is free, nobody took it
    Cl c = fx.join(Role::Editor);
    REQUIRE(c.role == Role::Editor);
    REQUIRE(fx.hub.client_count() == 2);
}

TEST_CASE("saving needs a path; undo is bounded; paths reach the whole file system", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    REQUIRE(is_error(a.req(req::Save{std::nullopt}), "no path yet"));
    REQUIRE(is_error(a.req(req::Undo{}), "nothing to undo"));
    for (int i = 0; i < 210; ++i)
        a.create("bang");
    int undone = 0;
    while (std::holds_alternative<res::Ok>(a.req(req::Undo{})))
        ++undone;
    REQUIRE(undone == 200);
    // outside the root: a save by an absolute path and through `..`, and a link that leads out
    const fs::path outside = fx.root.parent_path() / (fx.root.filename().string() + "-out");
    fs::create_directories(outside);
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Save{(outside / "x").string()})));
    REQUIRE(fs::exists(outside / "x.hyp"));
    std::error_code ec;
    fs::create_directory_symlink(outside, fx.root / "link", ec);
    if (!ec)
        REQUIRE(std::holds_alternative<res::Files>(a.req(req::ListFiles{"link"})));
    fs::remove_all(outside);
}

TEST_CASE("the engine's settings: anyone reads them, the editor changes them (X-35)", "[hub]")
{
    {
        Fixture plain; // an engine without settings refuses both
        Cl a = plain.join(Role::Editor);
        REQUIRE(std::holds_alternative<res::Error>(a.req(req::GetEngineSettings{})));
    }
    auto saved = std::make_shared<EngineSettings>();
    std::vector<std::string> lines;
    Fixture fx(false, Fixture::make_root(), [&](HubConfig &c) {
        const auto get = [saved] {
            res::EngineSettings r;
            r.settings = *saved;
            r.file = "/tmp/hyd.json";
            r.restart = !saved->python_venv.empty();
            return r;
        };
        c.settings = HubConfig::Settings{
            get,
            [saved,
             get](const EngineSettings &s) -> std::expected<res::EngineSettings, std::string> {
                if (s.python_venv == "/nowhere")
                    return std::unexpected(std::string("/nowhere: not a virtual environment"));
                *saved = s;
                return get();
            }};
        c.log = [&lines](const std::string &l) { lines.push_back(l); };
    });
    Cl ed = fx.join(Role::Editor);
    Cl viewer = fx.join(Role::Viewer);
    const auto got = viewer.req(req::GetEngineSettings{});
    REQUIRE(std::get<res::EngineSettings>(got).file == "/tmp/hyd.json");
    // a viewer may not change them
    REQUIRE(std::holds_alternative<res::Error>(
        viewer.req(req::SetEngineSettings{{"/home/u/venv", 0, "", {}}})));
    REQUIRE(saved->python_venv.empty());
    // a bad venv is refused with the reason, a good one saved
    const auto bad = ed.req(req::SetEngineSettings{{"/nowhere", 0, "", {}}});
    REQUIRE(std::get<res::Error>(bad).message.find("not a virtual") != std::string::npos);
    const auto ok = ed.req(req::SetEngineSettings{{"/home/u/venv", 250, "pylsp", {"/opt/libs"}}});
    REQUIRE(std::get<res::EngineSettings>(ok).settings ==
            EngineSettings{"/home/u/venv", 250, "pylsp", {"/opt/libs"}});
    REQUIRE(std::get<res::EngineSettings>(ok).restart);
    // the log says who came and who changed what
    REQUIRE(std::ranges::any_of(lines, [](const std::string &l) {
        return l.find("joined as editor") != std::string::npos;
    }));
    REQUIRE(std::ranges::any_of(lines, [](const std::string &l) {
        return l.find("settings changed") != std::string::npos;
    }));
}

TEST_CASE("a value sent for an argument goes into the text and the node keeps running (X-36)",
          "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId m = a.create("metro 100");
    const NodeId c = a.create("counter");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Connect{p(m, 0), p(c, 0)})));
    fx.hub.handle(fx.engine, a.id, Subscribe{1, p(c, 0), 1000.0f});
    const auto last = [&] {
        std::optional<std::int64_t> got;
        a.absorb();
        while (auto msg =
                   a.take([](const ServerMsg &x) { return std::holds_alternative<Values>(x); }))
            for (const auto &[sub, v] : std::get<Values>(*msg).items)
                if (const auto n = v.as_i64())
                    got = n;
        return got;
    };
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::SendValue{p(m, 0), Value::bang()})));
    fx.tick(250ms);
    const auto before = last();
    REQUIRE(before.has_value());
    // the interval through its inlet, and the box says it
    REQUIRE(std::holds_alternative<res::Ok>(
        a.req(req::SendAndSet{p(m, 1), Value::from(50.0), "metro 50"})));
    a.absorb();
    REQUIRE(a.snapshot.node(m)->text == "metro 50");
    // still running, now faster: not made again (a new metro would wait for a bang)
    fx.tick(500ms);
    const auto after = last();
    REQUIRE(after.has_value());
    REQUIRE(*after - *before >= 8);
    // another type is refused
    REQUIRE(std::holds_alternative<res::Error>(
        a.req(req::SendAndSet{p(m, 1), Value::from(20.0), "delay 20"})));
}

TEST_CASE("a chart's data, every point, for a file (X-37)", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Viewer); // anyone may ask
    Cl ed = fx.join(Role::Editor);
    const NodeId c = ed.create("chart");
    REQUIRE(std::holds_alternative<res::Ok>(ed.req(req::SendValue{p(c, 0), Value::from(1.5)})));
    const auto got = a.req(req::ExportData{c});
    const auto &d = std::get<res::NodeData>(got);
    REQUIRE(d.node == c);
    REQUIRE(d.wall_base_ns > 0);
    REQUIRE(d.data.get_if<ListPtr>() != nullptr);
    const NodeId m = ed.create("metro 100");
    REQUIRE(std::holds_alternative<res::Error>(a.req(req::ExportData{m}))); // nothing to give
}

TEST_CASE("presets: the widgets' values stored, recalled, saved with the patch (X-43)", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    Cl v = fx.join(Role::Viewer);
    const NodeId s = a.create("slider @max 10");
    const NodeId t = a.create("toggle");
    const NodeId txt = a.create("textedit");
    const NodeId chart = a.create("chart"); // not an input: not kept
    (void)chart;
    // a slider inside a subpatch too
    const NodeId sp = a.create("p inner");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::EnterSub{sp})));
    const NodeId inner = a.create("knob");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::WidgetInput{inner, F(0.25)})));
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::ExitSub{})));

    REQUIRE(std::get<res::Presets>(v.req(req::ListPresets{})).names.empty());
    REQUIRE(is_error(a.req(req::StorePreset{"  "}), "needs a name"));
    a.req(req::WidgetInput{s, F(4.0)});
    a.req(req::WidgetInput{t, I(1)});
    a.req(req::WidgetInput{txt, Value::string("hello")});
    REQUIRE(std::get<res::Presets>(a.req(req::StorePreset{"one"})).names ==
            std::vector<std::string>{"one"});
    REQUIRE(is_error(v.req(req::StorePreset{"x"}), "read-only")); // viewers do not store
    const Preset &stored = fx.engine.presets().at(0);
    REQUIRE(stored.values.size() == 4); // slider, toggle, textedit, the knob inside
    REQUIRE(std::ranges::any_of(stored.values, [&](const PresetValue &pv) {
        return pv.path.size() == 2 && pv.path[0] == sp && pv.value == F(0.25);
    }));

    // change everything, recall: back as stored
    a.req(req::WidgetInput{s, F(9.0)});
    a.req(req::WidgetInput{t, I(0)});
    a.req(req::WidgetInput{txt, Value::string("bye")});
    REQUIRE(std::get<res::Presets>(a.req(req::StorePreset{"two"})).names ==
            std::vector<std::string>{"one", "two"});
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::RecallPreset{"one"})));
    REQUIRE(fx.engine.ui_state(s) == F(4.0));
    REQUIRE(fx.engine.ui_state(t) == Value::from(true));
    REQUIRE(fx.engine.ui_state(txt) == Value::string("hello"));
    REQUIRE(is_error(a.req(req::RecallPreset{"nope"}), "no preset"));
    REQUIRE(is_error(v.req(req::RecallPreset{"two"}), "read-only")); // as WidgetInput
    // the same name again replaces it
    a.req(req::WidgetInput{s, F(1.0)});
    REQUIRE(std::get<res::Presets>(a.req(req::StorePreset{"one"})).names.size() == 2);
    a.req(req::RecallPreset{"two"});
    REQUIRE(fx.engine.ui_state(s) == F(9.0));
    a.req(req::RecallPreset{"one"});
    REQUIRE(fx.engine.ui_state(s) == F(1.0));

    // saved with the patch, and back on Open; a deleted widget is skipped
    a.absorb();
    REQUIRE(a.snapshot.doc.dirty);
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Save{"presets.hyp"})));
    const auto file = Patch::from_json_str([&] {
        std::ifstream in(fx.root / "presets.hyp");
        std::stringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }());
    REQUIRE(file);
    // as stored (a text comes back from the file as a symbol: the same text for the widget)
    REQUIRE(file->presets.size() == 2);
    REQUIRE(file->presets[0].name == "one");
    REQUIRE(file->presets[0].values.size() == fx.engine.presets()[0].values.size());
    REQUIRE(std::get<res::Presets>(a.req(req::DeletePreset{"two"})).names ==
            std::vector<std::string>{"one"});
    REQUIRE(is_error(a.req(req::DeletePreset{"two"}), "no preset"));
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Open{"presets.hyp"})));
    REQUIRE(std::get<res::Presets>(a.req(req::ListPresets{})).names ==
            std::vector<std::string>{"one", "two"});
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::DeleteNodes{{t}})));
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::RecallPreset{"two"})));
    REQUIRE(fx.engine.ui_state(s) == F(9.0));
    REQUIRE(fx.engine.ui_state(txt) == Value::string("bye"));
    a.req(req::RecallPreset{"one"});
    REQUIRE(fx.engine.ui_state(txt) == Value::string("hello"));
}

TEST_CASE("a kept session: saved, resumed with or without the widgets (X-46)", "[hub]")
{
    Fixture fx;
    Cl a = fx.join(Role::Editor);
    const NodeId s = a.create("slider @max 10");
    const NodeId t = a.create("toggle");
    const NodeId pr = a.create("print");
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Connect{p(s, 0), p(pr, 0)})));
    a.req(req::WidgetInput{s, F(6.0)});
    a.req(req::WidgetInput{t, I(1)});
    const SavedSession kept = fx.hub.save_session(fx.engine, "boot-1");
    REQUIRE(kept.dirty);
    REQUIRE(!kept.path);
    REQUIRE(kept.widgets.size() == 2);
    const auto again = parse_saved_session(to_json(kept));
    REQUIRE(again);
    REQUIRE(again->boot == "boot-1");
    REQUIRE(again->patch == kept.patch);
    REQUIRE(again->widgets.size() == 2);
    REQUIRE(!parse_saved_session("{\"format\":\"other\"}"));

    // a new engine and hub, as after a restart
    Fixture fresh;
    auto r = fresh.hub.resume(fresh.engine, *again, true);
    REQUIRE(r);
    REQUIRE(fresh.engine.ui_state(s) == F(6.0));
    REQUIRE(fresh.engine.ui_state(t) == Value::from(true));
    Cl b = fresh.join(Role::Editor);
    REQUIRE(b.snapshot.doc.dirty); // the unsaved edits are still unsaved
    REQUIRE(b.snapshot.node(pr) != nullptr);
    // after a reboot: the document, not the values
    Fixture cold;
    REQUIRE(cold.hub.resume(cold.engine, *again, false));
    REQUIRE(cold.engine.ui_state(s) == F(0.0));

    // a saved document is read from its file again (it may have changed since)
    REQUIRE(std::holds_alternative<res::Ok>(a.req(req::Save{"kept.hyp"})));
    SavedSession saved = fx.hub.save_session(fx.engine, "boot-1");
    REQUIRE(!saved.dirty);
    REQUIRE(saved.path == std::optional<std::string>("kept.hyp"));
    saved.patch = "not a patch"; // not used
    fs::create_directories(fx.root / "other");
    Fixture other(false, fx.root / "other");
    fs::copy_file(fx.root / "kept.hyp", other.root / "kept.hyp");
    REQUIRE(other.hub.resume(other.engine, saved, true));
    REQUIRE(other.engine.ui_state(s) == F(6.0));
    saved.path = "gone.hyp";
    REQUIRE(!other.hub.resume(other.engine, saved, true)); // nothing to read: an error
}

TEST_CASE("a file is replaced whole (X-46)", "[hub]")
{
    Fixture fx;
    const fs::path f = fx.root / "deep" / "state.json";
    REQUIRE(write_file_atomically(f, "one"));
    REQUIRE(write_file_atomically(f, "two"));
    std::ifstream in(f);
    std::string got;
    std::getline(in, got);
    REQUIRE(got == "two");
    REQUIRE(!fs::exists(f.string() + ".tmp"));
    REQUIRE(!kernel_boot_id().empty()); // Linux
}

TEST_CASE("the editor reads and writes the files of the engine's machine (X-48)", "[hub]")
{
    Fixture fx;
    Cl ed = fx.join(Role::Editor);
    Cl viewer = fx.join(Role::Viewer);
    const std::vector<std::uint8_t> bytes{'a', 0, 255, '\n'};
    REQUIRE(std::holds_alternative<res::Ok>(ed.req(req::WriteFile{"t.bin", bytes, false})));
    REQUIRE(fs::file_size(fx.root / "t.bin") == 4);
    // there already: only with overwrite
    REQUIRE(is_error(ed.req(req::WriteFile{"t.bin", {'x'}, false}), "exists:"));
    REQUIRE(std::holds_alternative<res::Ok>(ed.req(req::WriteFile{"t.bin", bytes, true})));
    const auto got = ed.req(req::ReadFile{"t.bin"});
    REQUIRE(std::get<res::FileData>(got).data == bytes);
    // an absolute path, a folder, a missing one
    REQUIRE(std::get<res::FileData>(ed.req(req::ReadFile{(fx.root / "t.bin").string()})).data ==
            bytes);
    REQUIRE(std::holds_alternative<res::Error>(ed.req(req::ReadFile{"."})));
    REQUIRE(std::holds_alternative<res::Error>(ed.req(req::ReadFile{"nope.csv"})));
    REQUIRE(std::holds_alternative<res::Error>(ed.req(req::WriteFile{"no/such/dir/x", {}, true})));
    // a viewer neither reads nor writes
    REQUIRE(std::holds_alternative<res::Error>(viewer.req(req::ReadFile{"t.bin"})));
    REQUIRE(std::holds_alternative<res::Error>(viewer.req(req::WriteFile{"v.bin", {}, true})));
    REQUIRE(!fs::exists(fx.root / "v.bin"));
}

TEST_CASE("the editor makes a folder on the engine's machine", "[hub]")
{
    Fixture fx;
    Cl ed = fx.join(Role::Editor);
    Cl viewer = fx.join(Role::Viewer);
    REQUIRE(std::holds_alternative<res::Ok>(ed.req(req::MakeDir{"new"})));
    REQUIRE(fs::is_directory(fx.root / "new"));
    REQUIRE(is_error(ed.req(req::MakeDir{"new"}), "exists:"));
    REQUIRE(std::holds_alternative<res::Ok>(ed.req(req::MakeDir{(fx.root / "new/in").string()})));
    REQUIRE(fs::is_directory(fx.root / "new" / "in"));
    REQUIRE(std::holds_alternative<res::Error>(ed.req(req::MakeDir{"no/such/dir"})));
    REQUIRE(std::holds_alternative<res::Error>(viewer.req(req::MakeDir{"v"})));
    REQUIRE(!fs::exists(fx.root / "v"));
}
