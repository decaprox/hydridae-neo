// The front panel: operating widgets, Arrange (drag, resize, put on / take off, new widget).
#include <filesystem>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/panel_canvas.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::client::testing;
using protocol::Role;

namespace {

struct Rig
{
    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
    LoopbackTransport t{hub, engine, 1, Role::Editor};
    client::Session s{t, "loop"};
    Editor ed{s};
    PanelCanvas pc{ed};
    hub::Hub::Clock::time_point now = hub::Hub::Clock::now();
    Rig() { step(); }
    void step()
    {
        s.poll();
        ed.sync();
    }
    void flush()
    {
        now += std::chrono::milliseconds(100);
        hub.on_events(engine.drain_events());
        hub.flush(engine, now);
        step();
    }
    NodeId widget(const char *text, float px, float py, float w, float h)
    {
        REQUIRE(ed.add_object(text, {0, 0}));
        step();
        const NodeId id = *ed.selection.begin();
        s.req(protocol::req::SetPanel{id, PanelPlacement{{px, py}, {w, h}}});
        step();
        return id;
    }
    Vec2 centre(NodeId id)
    {
        const Rect r = pc.rect_of(*s.snapshot.node(id));
        return {r.x + r.w / 2, r.y + r.h / 2};
    }
};

} // namespace

TEST_CASE("only widgets with a placement are on the panel, at margin plus position", "[panel]")
{
    Rig r;
    const NodeId a = r.widget("slider", 20, 30, 140, 22);
    r.ed.add_object("print", {0, 0});
    r.step();
    REQUIRE(r.pc.panel_nodes().size() == 1);
    REQUIRE(r.pc.rect_of(*r.s.snapshot.node(a)) == Rect{30, 40, 140, 22});
    REQUIRE(r.pc.content_size() == Vec2{20 + 140 + 20, 30 + 22 + 20});
    r.pc.pan = {5, 5};
    REQUIRE(r.pc.rect_of(*r.s.snapshot.node(a)).x == 35);
}

TEST_CASE("widgets are operated on the panel like in run mode", "[panel]")
{
    Rig r;
    const NodeId t = r.widget("toggle", 0, 0, 24, 24);
    const NodeId b = r.widget("button", 40, 0, 30, 30);
    const Vec2 ct = r.centre(t);
    r.pc.press(ct, true);
    r.pc.release(ct);
    r.flush();
    REQUIRE(r.s.ui_states.at(t) == Value::from(true));
    const Vec2 cb = r.centre(b);
    r.pc.press(cb, true);
    r.pc.release(cb);
    r.flush();
    REQUIRE(r.s.ui_states.at(b) == Value::from(std::int64_t{1}));
    // a double click on a number asks for the editor
    const NodeId n = r.widget("number", 0, 60, 80, 22);
    r.pc.press(r.centre(n), true, true);
    REQUIRE(r.pc.number_edit == std::optional<NodeId>(n));
    r.pc.commit_number_edit("7");
    r.flush();
    REQUIRE(r.s.ui_states.at(n) == Value::from(7.0));
}

TEST_CASE("Arrange drags and resizes with SetPanel; operating stops", "[panel]")
{
    Rig r;
    const NodeId a = r.widget("slider", 0, 0, 140, 22);
    r.pc.arrange = true;
    const Vec2 c = r.centre(a);
    r.pc.press(c, true);
    REQUIRE(r.pc.selected == std::optional<NodeId>(a));
    r.pc.move({c.x + 33, c.y + 12});
    const auto live = r.pc.live_rect(*r.s.snapshot.node(a));
    REQUIRE(live.has_value());
    REQUIRE(live->x == r.pc.rect_of(*r.s.snapshot.node(a)).x + 33);
    r.pc.release({c.x + 33, c.y + 12});
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->pos == std::array<float, 2>{33, 12});
    REQUIRE_FALSE(
        (r.s.ui_states.contains(a) && r.s.ui_states.at(a) != Value::from(0.0))); // not operated

    // the bottom-right corner resizes
    const Rect rect = r.pc.rect_of(*r.s.snapshot.node(a));
    const Vec2 corner{rect.right() - 2, rect.bottom() - 2};
    r.pc.press(corner, true);
    r.pc.move({corner.x + 20, corner.y + 10});
    r.pc.release({corner.x + 20, corner.y + 10});
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->size == std::array<float, 2>{160, 32});
    // never smaller than 10x10
    const Rect r2 = r.pc.rect_of(*r.s.snapshot.node(a));
    const Vec2 c2{r2.right() - 2, r2.bottom() - 2};
    r.pc.press(c2, true);
    r.pc.release({c2.x - 500, c2.y - 500});
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->size == std::array<float, 2>{10, 10});
}

TEST_CASE("Arrange: put on the panel, take off, and new widgets land below the others", "[panel]")
{
    Rig r;
    REQUIRE_FALSE(r.pc.new_widget("knob")); // not in Arrange mode
    r.pc.arrange = true;
    r.ed.add_object("slider", {0, 0});
    r.step();
    const NodeId a = *r.ed.selection.begin();
    REQUIRE(r.pc.put_on_panel(a));
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel.has_value());
    REQUIRE_FALSE(r.pc.put_on_panel(a)); // already there
    REQUIRE(r.pc.new_widget("knob"));
    r.step();
    r.step();
    const auto nodes = r.pc.panel_nodes();
    REQUIRE(nodes.size() == 2);
    // the second is below the first with a 24 unit gap
    REQUIRE(nodes[1]->panel->pos[1] == nodes[0]->panel->pos[1] + nodes[0]->panel->size[1] + 24);
    REQUIRE_FALSE(r.pc.new_widget("print")); // not a widget kind
    REQUIRE(r.pc.remove_from_panel(a));
    r.step();
    REQUIRE_FALSE(r.s.snapshot.node(a)->panel.has_value());
}

TEST_CASE("a viewer neither arranges nor, without the engine's permission, operates", "[panel]")
{
    Rig a;
    const NodeId t = a.widget("toggle", 0, 0, 24, 24);
    LoopbackTransport t2(a.hub, a.engine, 2, Role::Viewer);
    client::Session s2(t2, "v");
    Editor ed2(s2);
    PanelCanvas pc2(ed2);
    s2.poll();
    ed2.sync();
    pc2.arrange = true;
    REQUIRE_FALSE(pc2.put_on_panel(t));
    pc2.arrange = false;
    const Rect r = pc2.rect_of(*s2.snapshot.node(t));
    pc2.press({r.x + 5, r.y + 5}, true);
    pc2.release({r.x + 5, r.y + 5});
    s2.poll();
    a.flush();
    REQUIRE(a.s.ui_states.at(t) == Value::from(false));
}
