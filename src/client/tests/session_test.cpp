// The client Session against a real Hub through a loopback transport: snapshots and diffs, replies
// with their follow-ups, subscriptions, widget input, logs, and the closing of a connection.
#include <chrono>

#include "catch_amalgamated.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::client;
using namespace hy::client::testing;
using namespace hy::protocol;
using namespace std::chrono_literals;

namespace {

struct World
{
    using Hub = hub::Hub;
    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
    Hub::Clock::time_point now = Hub::Clock::now();
    /// Time passes for the engine and the hub, then the hub sends what it has.
    void tick(std::chrono::milliseconds ms = 0ms)
    {
        if (ms.count() > 0)
            engine.advance(ms);
        now += ms;
        hub.on_events(engine.drain_events());
        hub.flush(engine, now);
    }
};

PortRef p(NodeId n, std::uint16_t port)
{
    return PortRef{n, port};
}

} // namespace

TEST_CASE("the welcome fills the session, edits arrive as diffs", "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    REQUIRE_FALSE(s.welcomed);
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.welcomed);
    REQUIRE(s.engine_version == "test");
    REQUIRE(s.can_edit());
    REQUIRE(s.can_operate());
    REQUIRE(s.snapshot.nodes.empty());
    REQUIRE_FALSE(s.node_types.empty());
    REQUIRE(s.doc_for("tgl") != nullptr); // by alias
    REQUIRE(s.doc_for("toggle") == s.doc_for("tgl"));
    REQUIRE(s.doc_for("nonesuch") == nullptr);

    s.request(req::CreateNode{"metro 100", {1, 2}}, Pending{Pending::Kind::Select});
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.snapshot.nodes.size() == 1);
    REQUIRE(s.select.has_value());
    REQUIRE(s.select->size() == 1);
    REQUIRE(s.snapshot.node(s.select->front())->text == "metro 100");
}

TEST_CASE("an error reply is logged and becomes the status", "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Viewer);
    Session s(t, "loop");
    s.poll();
    REQUIRE_FALSE(s.can_edit());
    s.req(req::CreateNode{"print", {0, 0}});
    s.poll();
    REQUIRE(s.status.has_value());
    REQUIRE(s.status->first.contains("read-only"));
    REQUIRE(s.logs.back().error);
}

TEST_CASE("copy goes to the clipboard, duplicate pastes shifted", "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    s.poll();
    s.request(req::CreateNode{"bang", {10, 10}}, Pending{Pending::Kind::Select});
    s.poll();
    const NodeId n = s.select->front();
    s.request(req::Copy{{n}}, Pending{Pending::Kind::Clipboard});
    s.poll();
    REQUIRE(s.clipboard.has_value());
    REQUIRE(s.clipboard->contains("bang"));
    s.request(req::Copy{{n}}, Pending{Pending::Kind::Duplicate});
    s.poll(); // the Fragment reply starts a Paste
    s.poll(); // the diff and the Pasted reply
    REQUIRE(s.snapshot.nodes.size() == 2);
    REQUIRE(s.select->size() == 1);
    REQUIRE(s.snapshot.node(s.select->front())->pos == std::array<float, 2>{30, 30});
}

TEST_CASE("files and the panel placement", "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    s.poll();
    s.request(req::ListFiles{"."}, Pending{Pending::Kind::Files});
    s.poll();
    REQUIRE(s.files.has_value());
    REQUIRE(s.files->first == ".");

    s.request(req::CreateNode{"slider", {0, 0}}, Pending{Pending::Kind::OnPanel, {150, 30}});
    s.poll(); // Created: select and place on the panel (the loopback confirms it at once)
    s.request(req::CreateNode{"knob", {0, 0}}, Pending{Pending::Kind::OnPanel, {60, 60}});
    s.poll();
    s.poll();
    // the second widget goes below the first, even before the engine has confirmed the first
    const auto &nodes = s.snapshot.nodes;
    REQUIRE(nodes.size() == 2);
    REQUIRE(nodes[0].panel.has_value());
    REQUIRE(nodes[1].panel.has_value());
    REQUIRE(nodes[0].panel->pos == std::array<float, 2>{20, 24});
    REQUIRE(nodes[1].panel->pos == std::array<float, 2>{20, 24 + 30 + 24});
    REQUIRE(s.reserved_panel.empty()); // confirmed by the diffs
}

TEST_CASE("a batch of panel placements is one request for our engine, one each for the Rust one",
          "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    s.poll();
    // our engine has the node `note` (X-18): it knows SetPanels
    REQUIRE(s.supports_panel_batch());
    NodeId ids[3];
    for (int i = 0; i < 3; ++i) {
        s.request(req::CreateNode{"toggle", {0, static_cast<float>(i * 30)}},
                  Pending{Pending::Kind::Select});
        s.poll();
        s.poll();
        ids[i] = s.snapshot.nodes.back().id;
    }
    const auto place = [](float y) { return PanelPlacement{{10, y}, {24, 24}}; };
    s.set_panels({{ids[0], place(0)}, {ids[1], place(40)}, {ids[2], place(80)}});
    s.poll();
    s.poll();
    for (int i = 0; i < 3; ++i)
        REQUIRE(s.snapshot.node(ids[i])->panel == place(40.0f * static_cast<float>(i)));
    // one request, one step of undo
    s.req(req::Undo{});
    s.poll();
    s.poll();
    for (const NodeId id : ids)
        REQUIRE_FALSE(s.snapshot.node(id)->panel.has_value());
    // an engine without our nodes (the Rust one) is sent a SetPanel for each: three steps
    s.node_types.clear();
    REQUIRE_FALSE(s.supports_panel_batch());
    s.set_panels({{ids[0], place(0)}, {ids[1], place(40)}, {ids[2], place(80)}});
    s.poll();
    s.poll();
    for (int i = 0; i < 3; ++i)
        REQUIRE(s.snapshot.node(ids[i])->panel.has_value());
    s.req(req::Undo{});
    s.poll();
    s.poll();
    REQUIRE(s.snapshot.node(ids[0])->panel.has_value());
    REQUIRE(s.snapshot.node(ids[1])->panel.has_value());
    REQUIRE_FALSE(s.snapshot.node(ids[2])->panel.has_value()); // only the last step was undone
    // nothing is sent for an empty list; a single placement is a plain SetPanel
    s.set_panels({});
    s.set_panels({{ids[2], place(80)}});
    s.poll();
    s.poll();
    REQUIRE(s.snapshot.node(ids[2])->panel == place(80));
}

TEST_CASE("subscriptions are declarative and values arrive by sub id", "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    s.poll();
    s.request(req::CreateNode{"metro 10 @autostart", {0, 0}}, Pending{Pending::Kind::Select});
    s.poll();
    const NodeId m = s.select->front();
    s.want_values({p(m, 0)});
    for (int i = 0; i < 6; ++i)
        w.tick(20ms);
    s.poll();
    REQUIRE(s.values.contains(p(m, 0)));
    // the same set again sends nothing; an empty set drops the value
    s.want_values({p(m, 0)});
    s.want_values({});
    REQUIRE_FALSE(s.values.contains(p(m, 0)));
    // deleting a node drops its values
    s.want_values({p(m, 0)});
    w.tick(20ms);
    s.poll();
    s.req(req::DeleteNodes{{m}});
    s.poll();
    REQUIRE_FALSE(s.values.contains(p(m, 0)));
}

TEST_CASE("widget input is held locally until the echo", "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    s.poll();
    s.request(req::CreateNode{"slider @max 10", {0, 0}}, Pending{Pending::Kind::Select});
    s.poll();
    const NodeId n = s.select->front();
    const auto t0 = Session::Clock::now();
    s.widget_input(n, Value::from(3.0), t0);
    REQUIRE(*s.widget_state(n, t0 + 100ms) == Value::from(3.0)); // the user's value
    w.tick(40ms);
    s.poll(t0 + 100ms);
    REQUIRE(s.ui_states.at(n) == Value::from(3.0));
    REQUIRE(s.widget_changed_ago(n, t0 + 600ms) > 0.0f);
    REQUIRE(s.widget_changed_ago(NodeId{999}) > 1e9f);
    // after the hold time the engine state wins
    s.ui_states.insert_or_assign(n, Value::from(5.0));
    REQUIRE(*s.widget_state(n, t0 + 500ms) == Value::from(5.0));
    REQUIRE(s.widget_state(NodeId{999}) == nullptr);
}

TEST_CASE("logs, node errors, status and the end of the connection", "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    s.poll();
    s.request(req::CreateNode{"print hi", {0, 0}}, Pending{Pending::Kind::Select});
    s.poll();
    const NodeId pr = s.select->front();
    s.req(req::SendValue{p(pr, 0), Value::from(std::int64_t{5})});
    w.tick();
    s.poll();
    REQUIRE(s.logs.back().text == "hi: 5");
    REQUIRE_FALSE(s.logs.back().error);

    s.request(req::CreateNode{"+ 1", {0, 0}}, Pending{Pending::Kind::Select});
    s.poll();
    const NodeId plus = s.select->front();
    s.req(req::SendValue{p(plus, 1), Value::symbol("x")}); // not a number: a node error
    s.poll();
    w.tick();
    s.poll();
    REQUIRE(s.logs.back().error);
    REQUIRE(s.snapshot.node(plus)->error.has_value());
    // a node that cannot be created is in error from the start
    s.request(req::CreateNode{"nosuchnode 1", {0, 0}}, Pending{Pending::Kind::Select});
    s.poll();
    REQUIRE(s.snapshot.node(s.select->front())->error.has_value());

    // the log is bounded
    for (int i = 0; i < 1100; ++i)
        s.req(req::ListFiles{"."});
    s.poll();
    REQUIRE(s.logs.size() <= 1000);

    t.close("gone");
    REQUIRE(s.poll() == std::optional<std::string>("gone"));
}

TEST_CASE("a rejected hello ends the session with the reason", "[client]")
{
    struct Fixed final : Transport
    {
        std::deque<NetEvent> q;
        void send(ClientMsg) override {}
        std::optional<NetEvent> poll() override
        {
            if (q.empty())
                return std::nullopt;
            NetEvent e = std::move(q.front());
            q.pop_front();
            return e;
        }
    } t;
    t.q.emplace_back(ServerMsg(Rejected{"invalid token"}));
    Session s(t, "x");
    REQUIRE(s.poll() == std::optional<std::string>("invalid token"));
    REQUIRE_FALSE(s.welcomed);
}

TEST_CASE("a move or a resize shows at once and does not jump back while the engine answers",
          "[client]")
{
    World w;
    LoopbackTransport t(w.hub, w.engine, 1, Role::Editor);
    Session s(t, "loop");
    s.poll();
    s.request(req::CreateNode{"toggle", {0, 0}}, Pending{});
    s.poll();
    REQUIRE(s.snapshot.nodes.size() == 1);
    const NodeId id = s.snapshot.nodes[0].id;
    // two moves before any answer: the view has the last at once, and keeps it through the diffs
    s.req(req::MoveNodes{{{id, {10, 10}}}});
    REQUIRE(s.snapshot.node(id)->pos == std::array<float, 2>{10, 10});
    s.req(req::MoveNodes{{{id, {40, 50}}}});
    REQUIRE(s.snapshot.node(id)->pos == std::array<float, 2>{40, 50});
    s.poll();
    REQUIRE(s.snapshot.node(id)->pos == std::array<float, 2>{40, 50});
    // a new size, at once
    s.req(req::SetAttr{id, "size", Value::list({Value::from(60.0), Value::from(60.0)})});
    REQUIRE(s.snapshot.node(id)->attrs.contains("size"));
    s.poll();
    REQUIRE(s.snapshot.node(id)->attrs.contains("size"));
    // a viewer's move is refused: the engine's place comes back
    LoopbackTransport tv(w.hub, w.engine, 2, Role::Viewer);
    Session v(tv, "loop");
    v.poll();
    v.req(req::MoveNodes{{{id, {300, 300}}}});
    REQUIRE(v.snapshot.node(id)->pos == std::array<float, 2>{300, 300});
    v.poll();
    REQUIRE(v.snapshot.node(id)->pos == std::array<float, 2>{40, 50});
}

TEST_CASE("X-41: a chart as new points ends where the whole states end", "[client]")
{
    World w;
    LoopbackTransport plain_t(w.hub, w.engine, 1, Role::Editor);
    Session plain(plain_t, "loop");
    LoopbackTransport series_t(w.hub, w.engine, 2, Role::Viewer);
    Session series(series_t, "loop");
    series_t.send(Options{true, false, false, 0});
    plain.poll();
    series.poll();
    plain.request(req::CreateNode{"chart 2 @span 1", {0, 0}}, Pending{Pending::Kind::Select});
    plain.poll();
    const NodeId c = plain.select->front();
    for (int i = 0; i < 300; ++i) { // 3 s at 100 Hz; the chart keeps 1.2 s
        plain.req(req::SendValue{p(c, std::uint16_t(i % 2)), Value::from(double(i))});
        w.tick(10ms);
        if (i % 7 == 0) {
            plain.poll();
            series.poll();
        }
    }
    w.tick(40ms);
    plain.poll();
    series.poll();
    REQUIRE(plain.ui_states.contains(c));
    REQUIRE(series.ui_states.contains(c));
    REQUIRE(series.ui_states.at(c) == plain.ui_states.at(c));
}

TEST_CASE("X-41: appended points older than what is held are dropped", "[client]")
{
    const auto xy = [](std::vector<double> x, std::vector<double> y) {
        return Value::list(
            {Value::array(Array::f64(std::move(x))), Value::array(Array::f64(std::move(y)))});
    };
    const Value held = Value::list({xy({1, 2, 3}, {10, 20, 30})});
    SeriesUpdate u{NodeId{1}, false, 2, {SeriesPoints{{2, 3, 4}, {20, 30, 40}}}};
    // 2 is older than what is held: dropped; 3 is not older (an equal time may be a new point)
    REQUIRE(apply_series(&held, u) == Value::list({xy({2, 3, 3, 4}, {20, 30, 30, 40})}));
    u.reset = true;
    REQUIRE(apply_series(&held, u) == Value::list({xy({2, 3, 4}, {20, 30, 40})}));
}
