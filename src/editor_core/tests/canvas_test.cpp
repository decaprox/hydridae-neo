// The canvas gestures, driven by synthetic mouse and key events against a real Hub.
#include <filesystem>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/canvas.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::client::testing;
using protocol::Role;

namespace {

struct World
{
    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
};

struct Rig
{
    using Hub = hub::Hub;
    World w;
    LoopbackTransport t;
    client::Session s;
    Editor ed;
    Canvas cv;
    explicit Rig(Role role = Role::Editor)
        : t(w.hub, w.engine, 1, role)
        , s(t, "loop")
        , ed(s)
        , cv(ed)
    {
        step();
    }
    Hub::Clock::time_point now = Hub::Clock::now();
    void step()
    {
        s.poll();
        ed.sync();
    }
    /// The engine sends what changed (widget states are rate limited), then the client reads it.
    void flush()
    {
        now += std::chrono::milliseconds(100);
        w.hub.on_events(w.engine.drain_events());
        w.hub.flush(w.engine, now);
        step();
    }
    /// A node made through the engine, at a patch position.
    NodeId add(const char *text, float x, float y)
    {
        REQUIRE(ed.add_object(text, {x, y}));
        step();
        return *ed.selection.begin();
    }
    Vec2 centre(NodeId id)
    {
        const Rect r = node_rect(*s.snapshot.node(id), ed.view);
        return {r.x + r.w / 2, r.y + r.h / 2};
    }
    void click(Vec2 p, Mods m = {})
    {
        cv.press(p, Button::Left, m);
        cv.release(p, Button::Left);
        step();
    }
    void drag(Vec2 a, Vec2 b)
    {
        cv.press(a, Button::Left);
        cv.move({(a.x + b.x) / 2, (a.y + b.y) / 2});
        cv.move(b);
        cv.release(b, Button::Left);
        step();
    }
};

} // namespace

TEST_CASE("a click selects, shift toggles, an empty click clears", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 100);
    r.ed.clear_selection();
    r.click(r.centre(a));
    REQUIRE(r.ed.selection == std::set<NodeId>{a});
    r.click(r.centre(b), {true});
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b});
    r.click(r.centre(a), {true});
    REQUIRE(r.ed.selection == std::set<NodeId>{b});
    r.click({600, 600});
    REQUIRE(r.ed.selection.empty());
}

TEST_CASE("dragging moves every selected node by whole units", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 10, 10);
    const NodeId b = r.add("print", 10, 100);
    r.ed.selection = {a, b};
    const Vec2 from = r.centre(a);
    r.cv.press(from, Button::Left);
    r.cv.move({from.x + 33, from.y + 7});
    REQUIRE(r.cv.move_offset() == Vec2{33, 7}); // for drawing the nodes in flight
    r.cv.release({from.x + 33.4f, from.y + 7}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.node(a)->pos == std::array<float, 2>{43, 17});
    REQUIRE(r.s.snapshot.node(b)->pos == std::array<float, 2>{43, 107});
    // a tiny movement is a click, not a move
    const Vec2 c = r.centre(a);
    r.cv.press(c, Button::Left);
    r.cv.release({c.x + 0.3f, c.y}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.node(a)->pos == std::array<float, 2>{43, 17});
}

TEST_CASE("an outlet dragged to an inlet of another node connects", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 100);
    const Rect ra = node_rect(*r.s.snapshot.node(a), r.ed.view);
    const Rect rb = node_rect(*r.s.snapshot.node(b), r.ed.view);
    const Vec2 out = outlet_pos(ra, 0, 1, 1.0f);
    const Vec2 in = inlet_pos(rb, 0, 1, 1.0f);
    r.cv.press(out, Button::Left);
    REQUIRE(r.cv.drag.kind == Drag::Kind::Connect);
    r.cv.move({in.x + 1, in.y + 1});
    REQUIRE(r.cv.hover.has_value()); // the inlet is highlighted
    r.cv.release({in.x + 1, in.y + 1}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.connections.size() == 1);
    // dropping on the same node does nothing
    const Vec2 own = inlet_pos(ra, 0, 1, 1.0f);
    r.drag(out, own);
    REQUIRE(r.s.snapshot.connections.size() == 1);
}

TEST_CASE("a wire can start at an inlet and end near an outlet; ports catch from a distance",
          "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 100);
    const Rect ra = node_rect(*r.s.snapshot.node(a), r.ed.view);
    const Rect rb = node_rect(*r.s.snapshot.node(b), r.ed.view);
    const Vec2 out = outlet_pos(ra, 0, 1, 1.0f);
    const Vec2 in = inlet_pos(rb, 0, 1, 1.0f);
    // pressed 7 px above the inlet (outside the box) and 6 px beside it: still the inlet
    r.cv.press({in.x + 6, in.y - 7}, Button::Left);
    REQUIRE(r.cv.drag.kind == Drag::Kind::Connect);
    REQUIRE(r.cv.drag.from_inlet);
    // let go 8 px below the outlet: still the outlet
    r.cv.move({out.x, out.y + 8});
    r.cv.release({out.x - 5, out.y + 8}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.connections.size() == 1);
    const Connection &c = r.s.snapshot.connections[0];
    REQUIRE(c.from.node == a);
    REQUIRE(c.to.node == b);
    // from an inlet to an inlet: nothing
    r.drag({in.x, in.y - 2}, {in.x + 1, in.y - 3});
    REQUIRE(r.s.snapshot.connections.size() == 1);
}

TEST_CASE("a selected connection is reshaped by pulling its run; Ctrl branches a new wire",
          "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 100, 120);
    const NodeId c = r.add("print", 200, 120);
    r.ed.connect(PortRef{a, 0}, PortRef{b, 0});
    r.step();
    auto lay = layout_connections(r.ed);
    REQUIRE(lay.size() == 1);
    REQUIRE(lay[0].path.size() == 4);
    const Vec2 mid{(lay[0].path[1].x + lay[0].path[2].x) / 2, lay[0].path[1].y};
    // the first click selects, the next press on it starts a bend
    r.cv.press(mid, Button::Left);
    r.cv.release(mid, Button::Left);
    REQUIRE(r.ed.selected_connection.has_value());
    r.cv.press(mid, Button::Left);
    REQUIRE(r.cv.drag.kind == Drag::Kind::Bend);
    const float y0 = lay[0].from.y, span = lay[0].to.y - y0;
    r.cv.move({mid.x, y0 + span * 0.8f});
    r.cv.release({mid.x, y0 + span * 0.8f}, Button::Left);
    REQUIRE(r.ed.bends.size() == 1);
    REQUIRE(std::fabs(r.ed.bends.begin()->second - 0.8f) < 1e-3f);
    lay = layout_connections(r.ed);
    REQUIRE(std::fabs(lay[0].path[1].y - (y0 + span * 0.8f)) < 1e-2f);
    // dragged nodes take their connections along
    const auto moved = layout_connections(r.ed, {a}, {30, 5});
    REQUIRE(moved[0].from.x == lay[0].from.x + 30);
    REQUIRE(moved[0].to.x == lay[0].to.x); // the other end stays
    // Ctrl on a connection: a branch from the same outlet to another inlet
    const Rect rc = node_rect(*r.s.snapshot.node(c), r.ed.view);
    const Vec2 in = inlet_pos(rc, 0, 1, 1.0f);
    const Vec2 mid2{(lay[0].path[1].x + lay[0].path[2].x) / 2, lay[0].path[1].y}; // after the bend
    r.cv.press(mid2, Button::Left, {false, true});
    REQUIRE(r.cv.drag.kind == Drag::Kind::Connect);
    REQUIRE_FALSE(r.cv.drag.from_inlet);
    r.cv.move(in);
    r.cv.release(in, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.connections.size() == 2);
    REQUIRE(r.s.snapshot.connections[1].from.node == a);
    // a removed connection forgets its form
    r.ed.select_connection(PortRef{a, 0}, PortRef{b, 0});
    r.ed.delete_selection();
    r.step();
    r.ed.sync();
    REQUIRE(r.ed.bends.empty());
}

TEST_CASE("a rubber band selects what it touches and adds to the selection", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 100);
    const NodeId c = r.add("bang", 400, 400);
    r.ed.clear_selection();
    r.drag({20, 20}, {120, 160}); // around a and b (the view offset is 40)
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b});
    r.cv.press({440, 440}, Button::Left, {true}); // shift: keep, empty place: a new band
    r.cv.release({480, 480}, Button::Left);
    r.step();
    REQUIRE(r.ed.selection.contains(a));
    (void)c;
}

TEST_CASE("clicking a connection selects it, delete removes it", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 100);
    r.ed.connect(PortRef{a, 0}, PortRef{b, 0});
    r.step();
    const Rect ra = node_rect(*r.s.snapshot.node(a), r.ed.view);
    const Vec2 out = outlet_pos(ra, 0, 1, 1.0f);
    // the line starts straight down from the outlet
    r.click({out.x + 1, out.y + 12});
    REQUIRE(r.ed.selected_connection.has_value());
    REQUIRE(r.cv.key(Key::Delete, {}, {0, 0}));
    r.step();
    REQUIRE(r.s.snapshot.connections.empty());
}

TEST_CASE("double click: a new box on empty space, a text editor on a node, into a subpatch",
          "[canvas]")
{
    Rig r;
    r.cv.press({300, 200}, Button::Left, {}, true);
    REQUIRE(r.cv.box_edit.has_value());
    REQUIRE_FALSE(r.cv.box_edit->node.has_value());
    REQUIRE(r.cv.box_edit->patch_pos == Vec2{260, 160});
    r.cv.commit_box_edit("metro 50");
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 1);
    const NodeId m = r.s.snapshot.nodes[0].id;
    REQUIRE(r.s.snapshot.node(m)->pos == std::array<float, 2>{260, 160});
    REQUIRE_FALSE(r.cv.box_edit.has_value());

    r.cv.press(r.centre(m), Button::Left, {}, true);
    REQUIRE(r.cv.box_edit->node == std::optional<NodeId>(m));
    r.cv.commit_box_edit("metro 75");
    r.step();
    REQUIRE(r.s.snapshot.node(m)->text == "metro 75");
    // empty text cancels
    r.cv.press({600, 500}, Button::Left, {}, true);
    r.cv.commit_box_edit("   ");
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 1);

    const NodeId sp = r.add("p inner", 0, 0);
    r.cv.press(r.centre(sp), Button::Left, {}, true);
    r.step();
    REQUIRE(r.s.snapshot.scope.size() == 1);
}

TEST_CASE("keys: N, Enter, Ctrl combinations", "[canvas]")
{
    Rig r;
    REQUIRE(r.cv.key(Key::N, {}, {140, 140}));
    REQUIRE(r.cv.box_edit->patch_pos == Vec2{100, 100});
    REQUIRE(r.cv.key(Key::Escape, {}, {}));
    REQUIRE_FALSE(r.cv.box_edit.has_value());
    REQUIRE_FALSE(r.cv.key(Key::Enter, {}, {})); // nothing selected
    const NodeId a = r.add("metro 100", 0, 0);
    REQUIRE(r.cv.key(Key::Enter, {}, {}));
    REQUIRE(r.cv.box_edit->node == std::optional<NodeId>(a));
    r.cv.cancel_box_edit();
    Mods ctrl;
    ctrl.ctrl = true;
    REQUIRE(r.cv.key(Key::C, ctrl, {}));
    r.step();
    REQUIRE(r.cv.key(Key::V, ctrl, {}));
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 2);
    REQUIRE(r.cv.key(Key::Z, ctrl, {}));
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 1);
    Mods cs = ctrl;
    cs.shift = true;
    REQUIRE(r.cv.key(Key::Z, cs, {})); // Ctrl+Shift+Z is redo
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 2);
    REQUIRE(r.cv.key(Key::A, ctrl, {}));
    REQUIRE(r.ed.selection.size() == 2);
    REQUIRE(r.cv.key(Key::E, ctrl, {}));
    REQUIRE(r.ed.run_mode);
    REQUIRE_FALSE(r.cv.key(Key::N, {}, {})); // locked
    REQUIRE_FALSE(r.cv.key(Key::Delete, {}, {}));
}

TEST_CASE("panning and zooming", "[canvas]")
{
    Rig r;
    const Vec2 o = r.ed.view.offset;
    r.cv.press({100, 100}, Button::Middle);
    r.cv.move({130, 90});
    REQUIRE(r.ed.view.offset == Vec2{o.x + 30, o.y - 10});
    r.cv.release({130, 90}, Button::Middle);
    REQUIRE(r.cv.drag.kind == Drag::Kind::None);
    r.cv.press({100, 100}, Button::Right);
    r.cv.move({100, 150});
    r.cv.release({100, 150}, Button::Right);
    REQUIRE(r.ed.view.offset.y == o.y + 40);
    const Vec2 before = r.ed.view.offset;
    r.cv.wheel({0, 0}, {0, 40});
    REQUIRE(r.ed.view.offset == Vec2{before.x, before.y - 40});
    Mods shift;
    shift.shift = true;
    r.cv.wheel({0, 0}, {0, 40}, shift);
    REQUIRE(r.ed.view.offset.x == before.x - 40);
    Mods ctrl;
    ctrl.ctrl = true;
    const Vec2 anchor{300, 200};
    const Vec2 under = r.ed.view.to_patch(anchor);
    r.cv.wheel(anchor, {0, -100}, ctrl);
    REQUIRE(r.ed.view.zoom < 1.0f);
    const Vec2 after = r.ed.view.to_screen(under);
    REQUIRE(std::fabs(after.x - anchor.x) < 1e-2f);
    REQUIRE(std::fabs(after.y - anchor.y) < 1e-2f);
}

TEST_CASE("a widget gets a resize handle that sets its size", "[canvas]")
{
    Rig r;
    const NodeId s = r.add("slider", 0, 0);
    REQUIRE(r.cv.resize_handle().has_value());
    const Rect h = *r.cv.resize_handle();
    const Vec2 p{h.x + 3, h.y + 3};
    r.drag(p, {p.x + 20, p.y + 8});
    const auto *n = r.s.snapshot.node(s);
    const auto it = n->attrs.find("size");
    REQUIRE(it != n->attrs.end());
    REQUIRE(it->second == Value::list({Value::from(160.0), Value::from(30.0)}));
    // the handle only exists for a single selected widget in edit mode
    r.add("print", 0, 100);
    REQUIRE_FALSE(r.cv.resize_handle().has_value());
}

TEST_CASE("a viewer can select and pan but not move or connect", "[canvas]")
{
    Rig a;
    const NodeId n = a.add("metro 100", 0, 0);
    // a second client, sharing the engine
    LoopbackTransport t2(a.w.hub, a.w.engine, 2, Role::Viewer);
    client::Session s2(t2, "viewer");
    Editor ed2(s2);
    Canvas cv2(ed2);
    s2.poll();
    ed2.sync();
    const Rect r = node_rect(*s2.snapshot.node(n), ed2.view);
    const Vec2 c{r.x + r.w / 2, r.y + r.h / 2};
    cv2.press(c, Button::Left);
    REQUIRE(ed2.selection == std::set<NodeId>{n});
    REQUIRE(cv2.drag.kind == Drag::Kind::None); // no move gesture without the lock
    cv2.release(c, Button::Left);
    cv2.press(c, Button::Left, {}, true);
    REQUIRE_FALSE(cv2.box_edit.has_value());
}

TEST_CASE("in run mode the widgets react to the mouse and send values to the engine",
          "[canvas][widgets]")
{
    Rig r;
    const NodeId s = r.add("slider @max 10", 0, 0);
    const NodeId t = r.add("toggle", 0, 60);
    const NodeId b = r.add("button", 100, 60);
    const NodeId n = r.add("number @max 100", 0, 120);
    REQUIRE_FALSE(r.cv.key(Key::E, {}, {})); // without Ctrl: nothing
    Mods ctrl;
    ctrl.ctrl = true;
    REQUIRE(r.cv.key(Key::E, ctrl, {}));
    REQUIRE(r.ed.run_mode);
    r.step();

    // the slider answers at once and follows the pointer
    const Rect rs = node_rect(*r.s.snapshot.node(s), r.ed.view);
    r.cv.press({rs.x + 72, rs.y + 10}, Button::Left);
    r.flush();
    REQUIRE(std::fabs(r.s.ui_states.at(s).as_f64().value() - 5.0) < 0.5); // inner width 136
    r.cv.move({rs.x + 142, rs.y + 10});
    r.cv.release({rs.x + 142, rs.y + 10}, Button::Left);
    r.flush();
    REQUIRE(std::fabs(r.s.ui_states.at(s).as_f64().value() - 10.0) < 0.1);

    // the toggle flips on a click
    r.click(r.centre(t));
    r.flush();
    REQUIRE(r.s.ui_states.at(t) == Value::from(true));
    r.click(r.centre(t));
    r.flush();
    REQUIRE(r.s.ui_states.at(t) == Value::from(false));

    // the button counts presses
    r.click(r.centre(b));
    r.click(r.centre(b));
    r.flush();
    REQUIRE(r.s.ui_states.at(b) == Value::from(std::int64_t{2}));

    // a double click on a number box asks for the editor; its text goes to the engine
    r.cv.press(r.centre(n), Button::Left, {}, true);
    REQUIRE(r.cv.number_edit == std::optional<NodeId>(n));
    r.cv.commit_number_edit("42.5");
    r.flush();
    REQUIRE(r.s.ui_states.at(n) == Value::from(42.5));
    r.cv.number_edit = n;
    r.cv.commit_number_edit("not a number");
    r.flush();
    REQUIRE(r.s.ui_states.at(n) == Value::from(42.5));

    // nothing but widgets reacts: a click on a plain box does not select
    r.ed.toggle_run_mode();
    const NodeId p = r.add("print", 300, 300);
    r.ed.toggle_run_mode();
    r.click(r.centre(p));
    REQUIRE(r.ed.selection.empty());
}

TEST_CASE("a viewer cannot operate widgets unless the engine allows it", "[canvas][widgets]")
{
    Rig a;
    const NodeId t = a.add("toggle", 0, 0);
    LoopbackTransport t2(a.w.hub, a.w.engine, 2, Role::Viewer);
    client::Session s2(t2, "viewer");
    Editor ed2(s2);
    Canvas cv2(ed2);
    s2.poll();
    ed2.sync();
    ed2.toggle_run_mode();
    const Rect r = node_rect(*s2.snapshot.node(t), ed2.view);
    cv2.press({r.x + 5, r.y + 5}, Button::Left);
    cv2.release({r.x + 5, r.y + 5}, Button::Left);
    s2.poll();
    a.flush();
    REQUIRE(a.s.ui_states.at(t) == Value::from(false)); // the click was refused (read-only)
}
