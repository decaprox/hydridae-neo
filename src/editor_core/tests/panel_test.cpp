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
    void release_all() { pc.release({0, 0}); }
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
    // without `fit` the old window's coordinates: scale 1, the corner at the margin
    REQUIRE(r.pc.zoom == 1);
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

TEST_CASE("a widget is put on the panel and taken off from the patch, not only in Arrange",
          "[panel]")
{
    // M12-04: widgets get on the panel only from the patch (the On panel flag); there is no
    // "New widget" on the panel any more, and it does not take Arrange to flip the flag
    Rig r;
    r.ed.add_object("slider", {0, 0});
    r.step();
    const NodeId a = *r.ed.selection.begin();
    REQUIRE_FALSE(r.pc.arrange);
    REQUIRE(r.pc.put_on_panel(a));
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel.has_value());
    REQUIRE_FALSE(r.pc.put_on_panel(a)); // already there
    r.ed.add_object("print", {0, 100});
    r.step();
    REQUIRE_FALSE(r.pc.put_on_panel(*r.ed.selection.begin())); // not a widget kind
    r.ed.add_object("knob", {0, 200});
    r.step();
    REQUIRE(r.pc.put_on_panel(*r.ed.selection.begin()));
    r.step();
    r.step();
    const auto nodes = r.pc.panel_nodes();
    REQUIRE(nodes.size() == 2);
    // the second is below the first with a 24 unit gap
    REQUIRE(nodes[1]->panel->pos[1] == nodes[0]->panel->pos[1] + nodes[0]->panel->size[1] + 24);
    REQUIRE(r.pc.remove_from_panel(a));
    r.step();
    REQUIRE_FALSE(r.s.snapshot.node(a)->panel.has_value());
}

TEST_CASE("the Widgets window lists the widgets of the patch, with the flag On panel", "[panel]")
{
    Rig r;
    const NodeId k = r.widget("knob", 0, 0, 70, 70);
    r.ed.add_object("slider", {0, 100});
    r.step();
    const NodeId sl = *r.ed.selection.begin();
    r.ed.add_object("print", {0, 200}); // not a widget
    r.step();
    r.ed.add_object("note # hello", {0, 300}); // a note is a row like the widgets (M12-05)
    r.step();
    const auto rows = r.pc.widget_rows();
    REQUIRE(rows.size() == 3);
    REQUIRE(rows[2].kind == "note");
    REQUIRE(rows[2].text == "hello"); // the first line of its text, without the heading mark
    REQUIRE_FALSE(rows[2].on_panel);
    REQUIRE(rows[0].id == k);
    REQUIRE(rows[0].kind == "knob");
    REQUIRE(rows[0].on_panel);
    REQUIRE(rows[1].id == sl);
    REQUIRE_FALSE(rows[1].on_panel);
    // the @label of a widget is kept
    r.s.req(protocol::req::SetAttr{k, "label", Value::symbol("hi")});
    r.step();
    r.step();
    REQUIRE(r.pc.widget_rows()[0].label == "hi");
}

TEST_CASE("the sheet is the whole view at 1:1 and the wheel zooms around the pointer", "[panel]")
{
    Rig r;
    const NodeId a = r.widget("slider", 100, 50, 200, 30);
    // before the view is known: 600 x 400
    REQUIRE(r.pc.sheet_size() == Vec2{600, 400});
    // the sheet is the view (owner, 2026-12-03): 1:1 from its top left corner, no margins
    r.pc.fit({1000, 700}, 40);
    REQUIRE(r.pc.zoom == Catch::Approx(1.0f));
    REQUIRE(r.pc.sheet_size() == Vec2{1000, 700});
    REQUIRE(r.pc.to_screen({0, 0}) == Vec2{0, 0});
    const Rect w = r.pc.rect_of(*r.s.snapshot.node(a));
    REQUIRE(w.x == Catch::Approx(100));
    REQUIRE(w.w == Catch::Approx(200));
    // a widget beyond the view makes the sheet larger
    const NodeId far = r.widget("slider", 1100, 20, 100, 30);
    REQUIRE(r.pc.sheet_size() == Vec2{1100 + 100 + panel_margin, 700});
    r.s.req(protocol::req::SetPanel{far, std::nullopt});
    r.step();
    REQUIRE(r.pc.to_panel(r.pc.to_screen({123, 45})).x == Catch::Approx(123));
    // the wheel: the point under the pointer stays
    const Vec2 at{500, 300};
    const Vec2 before = r.pc.to_panel(at);
    r.pc.zoom_at(at, 2.0f);
    REQUIRE(r.pc.user_zoom == Catch::Approx(2.0f));
    REQUIRE(r.pc.zoom == Catch::Approx(2.0f));
    const Vec2 after = r.pc.to_panel(at);
    REQUIRE(after.x == Catch::Approx(before.x).margin(0.01));
    REQUIRE(after.y == Catch::Approx(before.y).margin(0.01));
    r.pc.zoom_at(at, 1000.0f); // never beyond 8x
    REQUIRE(r.pc.user_zoom == Catch::Approx(8.0f));
    // presenting: the same sheet
    r.pc.user_zoom = 1;
    r.pc.pan = {0, 0};
    r.pc.present = true;
    r.pc.fit({1200, 600}, 0);
    REQUIRE(r.pc.zoom == Catch::Approx(1.0f));
    REQUIRE(r.pc.to_screen({0, 0}) == Vec2{0, 0});
}

TEST_CASE("gestures on a zoomed panel work in panel units", "[panel]")
{
    Rig r;
    const NodeId a = r.widget("slider", 100, 50, 200, 30);
    r.pc.arrange = true;
    r.pc.user_zoom = 2; // zoomed in with the wheel
    r.pc.fit({1000, 700}, 40);
    const float z = r.pc.zoom;
    REQUIRE(z > 1.5f);
    // a drag of 2z screen pixels is 2 panel units
    const Vec2 c = r.centre(a);
    r.pc.press(c, true);
    REQUIRE(r.ed.selection == std::set<NodeId>{a}); // the inspector follows the panel
    r.pc.move({c.x + 10 * z, c.y + 4 * z});
    const auto live = r.pc.live_rect(*r.s.snapshot.node(a));
    REQUIRE(live->x == Catch::Approx(r.pc.rect_of(*r.s.snapshot.node(a)).x + 10 * z));
    r.pc.release({c.x + 10 * z, c.y + 4 * z});
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->pos == std::array<float, 2>{110, 54});
    // the corner resizes in panel units too
    const Rect rect = r.pc.rect_of(*r.s.snapshot.node(a));
    const Vec2 corner{rect.right() - 2, rect.bottom() - 2};
    r.pc.press(corner, true);
    r.pc.release({corner.x + 20 * z, corner.y + 10 * z});
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->size == std::array<float, 2>{220, 40});
    // a click on the background clears the selection
    r.pc.press({5, 5}, true);
    r.pc.release({5, 5});
    REQUIRE(r.ed.selection.empty());
}

TEST_CASE("Arrange: a frame selects what it touches, select_all takes the panel only", "[panel]")
{
    Rig r;
    const NodeId a = r.widget("slider", 40, 40, 100, 22);
    const NodeId b = r.widget("slider", 40, 100, 100, 22);
    const NodeId c = r.widget("slider", 300, 300, 100, 22);
    r.ed.add_object("slider", {0, 0}); // in the patch only
    r.step();
    const NodeId off = *r.ed.selection.begin();
    const auto drag = [&](Vec2 from, Vec2 to, bool shift = false) {
        const Vec2 p = r.pc.to_screen(from), q = r.pc.to_screen(to);
        r.pc.press(p, true, false, shift);
        r.pc.move(q, shift);
        r.pc.release(q);
    };
    // locked: neither
    r.pc.select_all();
    drag({10, 10}, {200, 130});
    REQUIRE(r.ed.selection == std::set<NodeId>{off});
    r.pc.arrange = true;
    drag({200, 130}, {130, 10}); // backwards, over a part of them
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b});
    REQUIRE(r.pc.selected == std::optional<NodeId>(b));
    drag({290, 290}, {310, 310}, true); // Shift adds
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b, c});
    drag({290, 290}, {310, 310}); // without it, anew
    REQUIRE(r.ed.selection == std::set<NodeId>{c});
    drag({200, 200}, {210, 210}); // over nothing
    REQUIRE(r.ed.selection.empty());
    REQUIRE_FALSE(r.pc.selected.has_value());
    r.pc.select_all();
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b, c});
    // the group is dragged together
    const Vec2 at = r.centre(a);
    r.pc.snapping = false;
    r.pc.press(at, true);
    r.pc.release({at.x + 5, at.y + 7});
    r.step();
    REQUIRE(r.s.snapshot.node(c)->panel->pos == std::array<float, 2>{305, 307});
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

// ------------------------------------------------------------------ notes (M12-05)

TEST_CASE("a note on the panel lies under the other widgets and is not operated", "[panel][note]")
{
    Rig r;
    const NodeId t = r.widget("toggle", 100, 50, 24, 24);
    const NodeId n = r.widget("note # hello", 90, 40, 300, 40); // under the toggle
    const auto nodes = r.pc.panel_nodes();
    REQUIRE(nodes.size() == 2);
    REQUIRE(nodes[0]->id == n); // the note first: drawn first, hit last
    REQUIRE(nodes[1]->id == t);
    REQUIRE(r.pc.widget_at(r.centre(t))->id == t);
    // a click on the note operates nothing and Arrange selects it
    const Vec2 outside_toggle{r.pc.rect_of(*r.s.snapshot.node(n)).x + 200,
                              r.pc.rect_of(*r.s.snapshot.node(n)).y + 10};
    r.pc.press(outside_toggle, true);
    r.pc.release(outside_toggle);
    r.flush();
    REQUIRE_FALSE(r.pc.selected.has_value());
    r.pc.arrange = true;
    r.pc.press(outside_toggle, true);
    r.pc.release(outside_toggle);
    REQUIRE(r.pc.selected == std::optional<NodeId>(n));
    REQUIRE(r.ed.selection == std::set<NodeId>{n});
}

TEST_CASE("a note gets on the panel from the patch with the flag, 300 wide, one line high",
          "[panel][note]")
{
    Rig r;
    REQUIRE(r.ed.add_object("note # hi", {0, 0}));
    r.step();
    const NodeId n = *r.ed.selection.begin();
    REQUIRE(r.pc.put_on_panel(n));
    r.step();
    r.step();
    const auto *node = r.s.snapshot.node(n);
    REQUIRE(node->panel.has_value());
    REQUIRE(node->panel->size == std::array<float, 2>{note_width, note_line_height});
    REQUIRE(r.pc.fit_requests.contains(n)); // its height follows the text: the view measures
    // the Widgets window lists it with the first line of its text
    const auto rows = r.pc.widget_rows();
    REQUIRE(rows.size() == 1);
    REQUIRE(rows[0].kind == "note");
    REQUIRE(rows[0].on_panel);
    REQUIRE(r.pc.remove_from_panel(n));
}

TEST_CASE("a double click on the bare sheet makes a note at the grid and opens it for writing",
          "[panel][note]")
{
    Rig r;
    // not in Arrange: nothing
    r.pc.press({123, 57}, true, true);
    r.step();
    REQUIRE(r.pc.panel_nodes().empty());
    r.pc.arrange = true;
    r.widget("slider", 400, 300, 100, 22); // something else on the sheet
    r.pc.press({123, 57}, true, true);     // panel point (113, 47): the grid of 20
    r.release_all();
    r.step();
    r.step();
    r.step();
    r.pc.poll();
    // a node `note` is in the patch (under everything else), on the panel at the grid point
    const protocol::NodeView *note = nullptr;
    for (const protocol::NodeView &n : r.s.snapshot.nodes)
        if (n.ty == "note")
            note = &n;
    REQUIRE(note != nullptr);
    REQUIRE(note->panel.has_value());
    REQUIRE(note->panel->pos == std::array<float, 2>{120, 40});
    REQUIRE(note->panel->size == std::array<float, 2>{note_width, note_line_height});
    // selected, and opened for writing (the view opens the editor)
    REQUIRE(r.pc.selected == std::optional<NodeId>(note->id));
    REQUIRE(r.pc.note_edit == std::optional<NodeId>(note->id));
    REQUIRE(r.ed.selection == std::set<NodeId>{note->id});
    // done writing: the text and the measured height are sent
    r.pc.commit_note_edit("# Hello\nworld", 77);
    r.step();
    r.step();
    REQUIRE(r.pc.note_edit == std::nullopt);
    const protocol::NodeView *done = r.s.snapshot.node(note->id);
    REQUIRE(note_markdown(*done) == "# Hello\nworld");
    REQUIRE(done->panel->size == std::array<float, 2>{note_width, 77});
    REQUIRE(done->panel->pos == std::array<float, 2>{120, 40}); // it did not move
    // a viewer cannot make one
    LoopbackTransport t2(r.hub, r.engine, 2, Role::Viewer);
    client::Session s2(t2, "v");
    Editor ed2(s2);
    PanelCanvas pc2(ed2);
    s2.poll();
    ed2.sync();
    pc2.arrange = true;
    REQUIRE_FALSE(pc2.new_note_at({200, 200}));
    REQUIRE_FALSE(pc2.new_note_free());
}

TEST_CASE("a double click on a note in Arrange writes it; the Note button puts one below the rest",
          "[panel][note]")
{
    Rig r;
    r.pc.arrange = true;
    const NodeId n = r.widget("note # hi", 40, 40, 300, 40);
    r.pc.press(r.centre(n), true, true);
    REQUIRE(r.pc.note_edit == std::optional<NodeId>(n));
    r.pc.cancel_note_edit();
    REQUIRE_FALSE(r.pc.note_edit.has_value());
    // a double click on another widget writes nothing
    const NodeId s = r.widget("slider", 40, 200, 140, 22);
    r.pc.press(r.centre(s), true, true);
    REQUIRE_FALSE(r.pc.note_edit.has_value());
    // the button of the Widgets window: at the free place under everything, no click point needed
    r.pc.arrange = false;
    REQUIRE(r.pc.new_note_free());
    r.step();
    r.step();
    r.step();
    r.pc.poll();
    REQUIRE(r.pc.note_edit.has_value());
    const protocol::NodeView *made = r.s.snapshot.node(*r.pc.note_edit);
    REQUIRE(made != nullptr);
    REQUIRE(made->panel->pos[0] == 20);
    REQUIRE(made->panel->pos[1] == 200 + 22 + 24); // under the slider with the usual gap
}

TEST_CASE("tone, size and the bin of the format bar", "[panel][note]")
{
    Rig r;
    const NodeId n = r.widget("note # hi", 40, 40, 300, 40);
    REQUIRE(r.pc.set_note_tone(n, "weak"));
    REQUIRE_FALSE(r.pc.set_note_tone(n, "red"));
    r.step();
    r.step();
    REQUIRE(note_tone(*r.s.snapshot.node(n)) == "weak");
    // a size changes the first line only and asks the view to measure the note again
    r.s.req(protocol::req::SetAttr{n, "text", Value::string("Title\nbody")});
    r.step();
    r.step();
    REQUIRE(r.pc.set_note_size(n, 3)); // XL: #
    r.step();
    r.step();
    REQUIRE(note_markdown(*r.s.snapshot.node(n)) == "# Title\nbody");
    REQUIRE(r.pc.fit_requests.contains(n));
    REQUIRE(r.pc.set_note_size(n, 0)); // S: a paragraph again
    r.step();
    r.step();
    REQUIRE(note_markdown(*r.s.snapshot.node(n)) == "Title\nbody");
    REQUIRE_FALSE(r.pc.set_note_size(r.widget("slider", 0, 0, 10, 10), 1)); // not a note
    // the bin deletes the node, and undo brings it back
    r.pc.selected = n;
    REQUIRE(r.pc.delete_node(n));
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.node(n) == nullptr);
    REQUIRE_FALSE(r.pc.selected.has_value());
    r.ed.undo();
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.node(n) != nullptr);
}

TEST_CASE("the side markers of a selected note change its width, the left one moves its edge",
          "[panel][note]")
{
    Rig r;
    r.pc.arrange = true;
    const NodeId n = r.widget("note # hi", 100, 100, 300, 40);
    r.pc.press(r.centre(n), true); // select it
    r.pc.release(r.centre(n));
    REQUIRE(r.pc.selected == std::optional<NodeId>(n));
    // the right marker: 50 units wider
    const Rect rm = r.pc.note_marker(*r.s.snapshot.node(n), false);
    const Vec2 right{rm.x + rm.w / 2, rm.y + rm.h / 2};
    r.pc.press(right, true);
    r.pc.move({right.x + 50, right.y});
    const auto live = r.pc.live_rect(*r.s.snapshot.node(n));
    REQUIRE(live.has_value());
    REQUIRE(live->w == 350);
    r.pc.release({right.x + 50, right.y});
    r.step();
    REQUIRE(r.s.snapshot.node(n)->panel->size == std::array<float, 2>{350, 40});
    REQUIRE(r.s.snapshot.node(n)->panel->pos == std::array<float, 2>{100, 100});
    REQUIRE(r.pc.fit_requests.contains(n)); // the text reflows: the height follows
    // the left marker: the left edge moves, the right one stays
    const Rect lm = r.pc.note_marker(*r.s.snapshot.node(n), true);
    const Vec2 left{lm.x + lm.w / 2, lm.y + lm.h / 2};
    r.pc.press(left, true);
    r.pc.move({left.x - 40, left.y});
    r.pc.release({left.x - 40, left.y});
    r.step();
    REQUIRE(r.s.snapshot.node(n)->panel->pos[0] == 60);
    REQUIRE(r.s.snapshot.node(n)->panel->size[0] == 390);
    // never narrower than the least width
    const Rect rm2 = r.pc.note_marker(*r.s.snapshot.node(n), false);
    const Vec2 right2{rm2.x + rm2.w / 2, rm2.y + rm2.h / 2};
    r.pc.press(right2, true);
    r.pc.release({right2.x - 5000, right2.y});
    r.step();
    REQUIRE(r.s.snapshot.node(n)->panel->size[0] == note_min_width);
}

// ------------------------------------------------------------------ alignment (M12-06)

TEST_CASE("Shift selects several widgets on the panel and a member drags the whole group",
          "[panel][layout]")
{
    Rig r;
    const NodeId a = r.widget("slider", 20, 20, 100, 22);
    const NodeId b = r.widget("slider", 20, 80, 100, 22);
    const NodeId c = r.widget("slider", 300, 200, 100, 22);
    r.pc.arrange = true;
    r.pc.press(r.centre(a), true);
    r.pc.release(r.centre(a));
    r.pc.press(r.centre(b), true, false, true); // shift: add
    r.pc.release(r.centre(b));
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b});
    REQUIRE(r.pc.selected == std::optional<NodeId>(b));
    r.pc.press(r.centre(c), true, false, true);
    r.pc.release(r.centre(c));
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b, c});
    r.pc.press(r.centre(c), true, false, true); // shift again: take out
    r.pc.release(r.centre(c));
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b});
    // grabbing a member of the group drags both: a SetPanel for each
    const Vec2 from = r.centre(a);
    r.pc.press(from, true);
    r.pc.move({from.x + 40, from.y + 25});
    REQUIRE(r.pc.live_rect(*r.s.snapshot.node(a)).has_value());
    REQUIRE(r.pc.live_rect(*r.s.snapshot.node(b)).has_value());
    REQUIRE_FALSE(r.pc.live_rect(*r.s.snapshot.node(c)).has_value());
    r.pc.release({from.x + 40, from.y + 25});
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->pos == std::array<float, 2>{60, 45});
    REQUIRE(r.s.snapshot.node(b)->panel->pos == std::array<float, 2>{60, 105});
    REQUIRE(r.s.snapshot.node(c)->panel->pos == std::array<float, 2>{300, 200});
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b}); // the group is still the selection
    // a plain click on a widget outside the group selects it alone
    r.pc.press(r.centre(c), true);
    r.pc.release(r.centre(c));
    REQUIRE(r.ed.selection == std::set<NodeId>{c});
}

TEST_CASE("a widget dragged on the panel snaps to the edges of the others in panel units",
          "[panel][layout]")
{
    Rig r;
    const NodeId fixed = r.widget("slider", 100, 100, 140, 22);
    const NodeId moving = r.widget("slider", 100, 300, 100, 22);
    r.pc.arrange = true;
    r.pc.user_zoom = 2; // zoomed: 4 pixels are fewer than 4 units
    r.pc.fit({1000, 700}, 40);
    const float z = r.pc.zoom;
    REQUIRE(z > 1.5f);
    // 3 units off the left edge of `fixed` is 3z pixels: within 4 pixels it is snapped only when
    // the distance in pixels is under 4
    const Vec2 from = r.centre(moving);
    r.pc.press(from, true);
    r.pc.move({from.x + 1.5f / z * z, from.y}); // a move of 1.5 pixels: 1.5 / z units off
    REQUIRE_FALSE(r.pc.move_snap().guides.empty());
    r.pc.release({from.x + 1.5f, from.y});
    r.step();
    REQUIRE(r.s.snapshot.node(moving)->panel->pos[0] == 100); // 100 + 0.9 rounded, snapped to 100
    // 3 units is more than 4 pixels at this zoom: it stays where it was dropped
    const Vec2 c = r.centre(moving);
    r.pc.press(c, true);
    r.pc.move({c.x + 3 * z, c.y});
    REQUIRE(r.pc.move_snap().delta.x == 0);
    r.pc.release({c.x + 3 * z, c.y});
    r.step();
    REQUIRE(r.s.snapshot.node(moving)->panel->pos[0] == 103);
    (void)fixed;
}

TEST_CASE("align and distribute on the panel send a SetPanel for each object that moves",
          "[panel][layout]")
{
    Rig r;
    const NodeId a = r.widget("slider", 20, 20, 100, 22);
    const NodeId b = r.widget("knob", 160, 80, 60, 60);
    const NodeId c = r.widget("toggle", 400, 200, 24, 24);
    r.ed.selection = {a, b, c};
    REQUIRE_FALSE(r.pc.align_selection(Align::Left)); // not in Arrange
    r.pc.arrange = true;
    REQUIRE(r.pc.align_selection(Align::Left));
    r.step();
    for (const NodeId id : {a, b, c})
        REQUIRE(r.s.snapshot.node(id)->panel->pos[0] == 20);
    REQUIRE(r.s.snapshot.node(b)->panel->pos[1] == 80); // the other axis stays
    REQUIRE(r.s.snapshot.node(b)->panel->size == std::array<float, 2>{60, 60}); // and the sizes
    REQUIRE(r.pc.align_selection(Align::Bottom));
    r.step();
    const float bottom = r.s.snapshot.node(b)->panel->pos[1] + 60;
    for (const NodeId id : {a, c})
        REQUIRE(r.s.snapshot.node(id)->panel->pos[1] + r.s.snapshot.node(id)->panel->size[1] ==
                bottom);
    // distribute: three objects, equal gaps along y
    r.pc.press(r.centre(a), true); // a click alone: the selection is that one
    r.pc.release(r.centre(a));
    r.ed.selection = {a, b, c};
    REQUIRE(r.pc.align_selection(Align::Left) == false); // already there
    r.s.req(protocol::req::SetPanel{a, PanelPlacement{{20, 0}, {100, 22}}});
    r.s.req(protocol::req::SetPanel{b, PanelPlacement{{20, 40}, {60, 60}}});
    r.s.req(protocol::req::SetPanel{c, PanelPlacement{{20, 300}, {24, 24}}});
    r.step();
    REQUIRE(r.pc.distribute_selection(Distribute::Vertical));
    r.step();
    const auto *na = r.s.snapshot.node(a), *nb = r.s.snapshot.node(b), *nc = r.s.snapshot.node(c);
    const float g1 = nb->panel->pos[1] - (na->panel->pos[1] + na->panel->size[1]);
    const float g2 = nc->panel->pos[1] - (nb->panel->pos[1] + nb->panel->size[1]);
    REQUIRE(std::fabs(g1 - g2) <= 1.0f);
    // the outer two keep their place
    REQUIRE(na->panel->pos[1] == 0);
    REQUIRE(nc->panel->pos[1] == 300);
    // two are not enough to distribute; a viewer arranges nothing
    r.ed.selection = {a, b};
    REQUIRE_FALSE(r.pc.distribute_selection(Distribute::Vertical));
    LoopbackTransport t2(r.hub, r.engine, 2, Role::Viewer);
    client::Session s2(t2, "v");
    Editor ed2(s2);
    PanelCanvas pc2(ed2);
    s2.poll();
    ed2.sync();
    pc2.arrange = true;
    ed2.selection = {a, b, c};
    REQUIRE_FALSE(pc2.align_selection(Align::Left));
}

TEST_CASE("a group dragged or aligned on the panel is one step of undo (X-27)", "[panel][layout]")
{
    Rig r;
    const NodeId a = r.widget("slider", 20, 20, 100, 22);
    const NodeId b = r.widget("slider", 60, 80, 100, 22);
    const NodeId c = r.widget("slider", 300, 200, 100, 22);
    r.pc.arrange = true;
    REQUIRE(r.s.supports_panel_batch());
    // align: one undo puts all three back
    r.ed.selection = {a, b, c};
    REQUIRE(r.pc.align_selection(Align::Left));
    r.step();
    r.step();
    for (const NodeId id : {a, b, c})
        REQUIRE(r.s.snapshot.node(id)->panel->pos[0] == 20);
    r.ed.undo();
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->pos == std::array<float, 2>{20, 20});
    REQUIRE(r.s.snapshot.node(b)->panel->pos == std::array<float, 2>{60, 80});
    REQUIRE(r.s.snapshot.node(c)->panel->pos == std::array<float, 2>{300, 200});
    // drag a group of two: one undo
    r.ed.clear_selection();
    r.pc.press(r.centre(a), true);
    r.pc.release(r.centre(a));
    r.pc.press(r.centre(b), true, false, true);
    r.pc.release(r.centre(b));
    const Vec2 from = r.centre(a);
    r.pc.press(from, true);
    r.pc.move({from.x + 33, from.y + 21});
    r.pc.release({from.x + 33, from.y + 21});
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->pos == std::array<float, 2>{53, 41});
    REQUIRE(r.s.snapshot.node(b)->panel->pos == std::array<float, 2>{93, 101});
    r.ed.undo();
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.node(a)->panel->pos == std::array<float, 2>{20, 20});
    REQUIRE(r.s.snapshot.node(b)->panel->pos == std::array<float, 2>{60, 80});
    // an engine that does not know SetPanels (no `note`): a SetPanel each, so one undo is one
    // object
    r.s.node_types.clear();
    r.ed.selection = {a, b, c};
    REQUIRE(r.pc.align_selection(Align::Left));
    r.step();
    r.step();
    r.ed.undo();
    r.step();
    r.step();
    int back = 0;
    for (const NodeId id : {a, b, c})
        back += r.s.snapshot.node(id)->panel->pos[0] != 20;
    REQUIRE(back == 1); // only the last request was undone
}
