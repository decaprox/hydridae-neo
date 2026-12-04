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

TEST_CASE("an end of the selected wire is pulled to another port, or off to remove it", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 120);
    const NodeId c = r.add("print", 160, 120);
    r.ed.connect(PortRef{a, 0}, PortRef{b, 0});
    r.step();
    r.ed.select_connection(PortRef{a, 0}, PortRef{b, 0});
    const auto lay = layout_connections(r.ed);
    const Vec2 in_c = inlet_pos(node_rect(*r.s.snapshot.node(c), r.ed.view), 0, 1, 1.0f);
    // its inlet end goes to the other print: one wire, now to c, still selected
    r.cv.press(lay[0].to, Button::Left);
    REQUIRE(r.cv.drag.kind == Drag::Kind::Connect);
    REQUIRE(r.cv.drag.rewire.has_value());
    r.cv.move(in_c);
    r.cv.release(in_c, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.connections.size() == 1);
    REQUIRE(r.s.snapshot.connections[0].to.node == c);
    REQUIRE(r.ed.selected_connection == std::pair{PortRef{a, 0}, PortRef{c, 0}});
    // let go on nothing: the wire goes
    const auto lay2 = layout_connections(r.ed);
    r.cv.press(lay2[0].to, Button::Left);
    r.cv.move({400, 400});
    r.cv.release({400, 400}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.connections.empty());
}

TEST_CASE("an object is put into a wire: double click on it, or N with it selected", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 200);
    r.ed.connect(PortRef{a, 0}, PortRef{b, 0});
    r.step();
    const auto lay = layout_connections(r.ed);
    const Vec2 on{(lay[0].from.x + lay[0].to.x) / 2, (lay[0].from.y + lay[0].to.y) / 2};
    r.cv.press(on, Button::Left, {}, true);
    REQUIRE(r.cv.box_edit.has_value());
    REQUIRE(r.cv.box_edit->insert_into == std::pair{PortRef{a, 0}, PortRef{b, 0}});
    r.cv.commit_box_edit("+ 1");
    for (int i = 0; i < 4; ++i)
        r.step();
    // metro -> + -> print, the direct wire gone
    REQUIRE(r.s.snapshot.nodes.size() == 3);
    REQUIRE(r.s.snapshot.connections.size() == 2);
    NodeId plus{};
    for (const auto &n : r.s.snapshot.nodes)
        if (n.ty == "+")
            plus = n.id;
    for (const Connection &c : r.s.snapshot.connections)
        REQUIRE(
            ((c.from.node == a && c.to.node == plus) || (c.from.node == plus && c.to.node == b)));
    // N with a wire selected: into it as well
    r.ed.select_connection(PortRef{plus, 0}, PortRef{b, 0});
    REQUIRE(r.cv.key(Key::N, {}, {0, 0}));
    REQUIRE(r.cv.box_edit->insert_into == std::pair{PortRef{plus, 0}, PortRef{b, 0}});
    r.cv.cancel_box_edit();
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

    // a subpatch: its text too, as every box (the middle button opens it, in the view)
    const NodeId sp = r.add("p inner", 0, 0);
    r.cv.press(r.centre(sp), Button::Left, {}, true);
    r.step();
    REQUIRE(r.s.snapshot.scope.empty());
    REQUIRE(r.cv.box_edit->node == sp);
    r.cv.cancel_box_edit();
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
    REQUIRE_FALSE(r.cv.key(Key::E, ctrl, {})); // the lock key is the view's (Settings::lock_key)
    r.ed.toggle_run_mode();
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
    r.ed.toggle_run_mode(); // what the lock key does (PatchView)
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

// ------------------------------------------------------------------ alignment (M12-06)

namespace {
Rect units(Rig &r, NodeId id)
{
    return node_rect(*r.s.snapshot.node(id), View{{0, 0}, 1});
}
} // namespace

TEST_CASE(
    "align puts the selected nodes on an edge or the centre of the group, in one step of undo",
    "[canvas][layout]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 10, 10);
    const NodeId b = r.add("counter 0 16", 120, 60);
    const NodeId c = r.add("print", 300, 130);
    r.ed.selection = {a, b, c};
    REQUIRE(r.ed.align_selection(Align::Left));
    r.step();
    for (const NodeId id : {a, b, c})
        REQUIRE(units(r, id).x == 10);
    REQUIRE(units(r, b).y == 60); // the other axis stays
    // one request, one step: a single undo brings all three back
    r.ed.undo();
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.node(a)->pos == std::array<float, 2>{10, 10});
    REQUIRE(r.s.snapshot.node(b)->pos == std::array<float, 2>{120, 60});
    REQUIRE(r.s.snapshot.node(c)->pos == std::array<float, 2>{300, 130});
    // the right edges, the tops and the bottoms
    r.ed.selection = {a, b, c};
    REQUIRE(r.ed.align_selection(Align::Right));
    r.step();
    const float right = std::max({units(r, a).right(), units(r, b).right(), units(r, c).right()});
    for (const NodeId id : {a, b, c})
        REQUIRE(std::fabs(units(r, id).right() - right) <= 1.0f); // positions are whole units
    REQUIRE(r.ed.align_selection(Align::Top));
    r.step();
    for (const NodeId id : {a, b, c})
        REQUIRE(units(r, id).y == units(r, a).y);
    // already aligned: nothing to do, no request
    REQUIRE_FALSE(r.ed.align_selection(Align::Top));
    // one node, nothing to align to; a viewer cannot
    r.ed.selection = {a};
    REQUIRE_FALSE(r.ed.align_selection(Align::Left));
    Rig v(Role::Viewer);
    REQUIRE_FALSE(v.ed.align_selection(Align::Left));
}

TEST_CASE("distribute spreads three or more with equal gaps and keeps the outer two",
          "[canvas][layout]")
{
    Rig r;
    const NodeId a = r.add("toggle", 0, 0);
    const NodeId b = r.add("toggle", 30, 0);
    const NodeId c = r.add("toggle", 200, 0);
    r.ed.selection = {a, b};
    REQUIRE_FALSE(r.ed.distribute_selection(Distribute::Horizontal)); // two are not enough
    r.ed.selection = {a, b, c};
    REQUIRE(r.ed.distribute_selection(Distribute::Horizontal));
    r.step();
    REQUIRE(units(r, a).x == 0);
    REQUIRE(units(r, c).x == 200);
    const float gap1 = units(r, b).x - units(r, a).right(),
                gap2 = units(r, c).x - units(r, b).right();
    REQUIRE(std::fabs(gap1 - gap2) <= 1.0f); // whole units: at most one apart
    // vertical, on another axis
    const NodeId d = r.add("toggle", 0, 0);
    const NodeId e = r.add("toggle", 0, 20);
    const NodeId f = r.add("toggle", 0, 150);
    r.ed.selection = {d, e, f};
    REQUIRE(r.ed.distribute_selection(Distribute::Vertical));
    r.step();
    REQUIRE(std::fabs((units(r, e).y - units(r, d).bottom()) -
                      (units(r, f).y - units(r, e).bottom())) <= 1.0f);
    // run mode locks it
    r.ed.toggle_run_mode();
    REQUIRE_FALSE(r.ed.distribute_selection(Distribute::Vertical));
}

TEST_CASE("a dragged group snaps to the edges of the others within 4 pixels, and shows its guides",
          "[canvas][layout]")
{
    Rig r;
    // two toggles, 24 x 24: the edges are at x, x + 12, x + 24
    const NodeId fixed = r.add("toggle", 100, 100);
    const NodeId moving = r.add("toggle", 300, 200);
    r.ed.selection = {moving};
    const Vec2 from = r.centre(moving);
    // 203 to the left puts its left edge 3 off the left edge of `fixed` (3 px at zoom 1)
    r.cv.press(from, Button::Left);
    r.cv.move({from.x - 203, from.y});
    REQUIRE(r.cv.move_offset().x == -200); // snapped: the left edges are one
    REQUIRE_FALSE(r.cv.move_snap().guides.empty());
    bool vertical = false;
    for (const Guide &g : r.cv.move_snap().guides)
        vertical = vertical || (g.vertical && g.at == 100);
    REQUIRE(vertical);
    r.cv.release({from.x - 203, from.y}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.node(moving)->pos[0] == 100); // left to left
    REQUIRE(r.cv.move_snap().guides.empty());          // nothing left to draw
    // farther than the threshold from every edge and centre: no snap
    r.ed.selection = {moving};
    const Vec2 c = r.centre(moving);
    r.cv.press(c, Button::Left);
    r.cv.move({c.x + 30, c.y + 60});
    REQUIRE(r.cv.move_offset().x == 30);
    REQUIRE(r.cv.move_snap().guides.empty());
    r.cv.release({c.x + 30, c.y + 60}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.node(moving)->pos[0] == 130);
    // zoomed in, 4 pixels are fewer units: 3 units off is no longer within reach
    r.ed.view.zoom = 2;
    r.ed.selection = {moving};
    const Vec2 z = r.centre(moving);
    r.cv.press(z, Button::Left);
    r.cv.move({z.x - 66, z.y}); // 33 units to the left: x = 97, 3 units from 100
    REQUIRE(r.cv.move_offset().x == -33);
    r.cv.release({z.x - 66, z.y}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.node(moving)->pos[0] == 97);
    // the snap is a setting: off, the node lands where it was dropped
    r.ed.view.zoom = 1;
    r.cv.snapping = false;
    r.ed.selection = {moving};
    const Vec2 d = r.centre(moving);
    r.cv.press(d, Button::Left);
    r.cv.move({d.x + 2, d.y});
    r.cv.release({d.x + 2, d.y}, Button::Left);
    r.step();
    REQUIRE(r.s.snapshot.node(moving)->pos[0] == 99); // 2 off: it would have snapped to 100
    (void)fixed;
}

TEST_CASE("arrows move the selection by a unit, Shift by ten", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 100, 100);
    r.ed.select_only(a);
    REQUIRE(r.cv.key(Key::Right, {}, {}));
    r.step();
    REQUIRE(r.s.snapshot.node(a)->pos == std::array<float, 2>{101, 100});
    Mods shift;
    shift.shift = true;
    REQUIRE(r.cv.key(Key::Down, shift, {}));
    REQUIRE(r.cv.key(Key::Left, shift, {}));
    r.step();
    REQUIRE(r.s.snapshot.node(a)->pos == std::array<float, 2>{91, 110});
    r.ed.clear_selection();
    REQUIRE_FALSE(r.cv.key(Key::Up, {}, {})); // nothing selected
    r.ed.toggle_run_mode();
    r.ed.select_only(a);
    REQUIRE_FALSE(r.cv.key(Key::Up, {}, {})); // locked
}

TEST_CASE("autopatch: a new object goes under the selected one and is connected", "[canvas]")
{
    Rig r;
    const NodeId a = r.add("metro 100", 100, 100);
    r.ed.select_only(a);
    // N: the box editor opens under it
    REQUIRE(r.cv.key(Key::N, {}, {500, 500}));
    REQUIRE(r.cv.box_edit);
    REQUIRE(r.cv.box_edit->patch_pos.x == 100);
    REQUIRE(r.cv.box_edit->patch_pos.y > 100);
    r.cv.commit_box_edit("print hi");
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 2);
    const NodeId b = *r.ed.selection.begin(); // the new one is selected
    REQUIRE(b != a);
    REQUIRE(r.s.snapshot.node(b)->pos[0] == 100);
    REQUIRE(std::ranges::any_of(r.s.snapshot.connections, [&](const Connection &c) {
        return c.from == PortRef{a, 0} && c.to == PortRef{b, 0};
    }));
    // a chain: the new one is selected, the next goes under it; one without inlets is not
    // connected (loadbang has none)
    r.ed.add_object("loadbang", {0, 0});
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 3);
    REQUIRE(r.s.snapshot.connections.size() == 1);
    // nothing selected: where it was asked
    r.ed.clear_selection();
    r.ed.add_object("print x", {400, 40});
    r.step();
    r.step();
    const NodeId c = *r.ed.selection.begin();
    REQUIRE(r.s.snapshot.node(c)->pos == std::array<float, 2>{400, 40});
    REQUIRE(r.s.snapshot.connections.size() == 1);
}

TEST_CASE("a widget being resized is drawn at its new size, the engine gets it on release",
          "[canvas]")
{
    Rig r;
    const NodeId s = r.add("slider", 100, 100);
    r.ed.select_only(s);
    const auto h = r.cv.resize_handle();
    REQUIRE(h);
    const Vec2 at{h->x + 2, h->y + 2};
    r.cv.press(at, Button::Left);
    r.cv.move({at.x + 30, at.y + 18});
    const auto live = r.cv.resizing();
    REQUIRE(live);
    REQUIRE(live->first == s);
    REQUIRE(live->second.w == Catch::Approx(140 + 30));
    REQUIRE(live->second.h == Catch::Approx(22 + 18));
    REQUIRE(r.cv.resize_handle()->x == Catch::Approx(live->second.right() - 7)); // it follows
    r.step();
    REQUIRE_FALSE(r.s.snapshot.node(s)->attrs.contains("size")); // nothing sent yet
    r.cv.release({at.x + 30, at.y + 18}, Button::Left);
    r.step();
    REQUIRE_FALSE(r.cv.resizing());
    REQUIRE(r.s.snapshot.node(s)->attrs.at("size") ==
            Value::list({Value::from(170.0), Value::from(40.0)}));
}
