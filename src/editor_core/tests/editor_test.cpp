// The editor controller against a real Hub through a loopback (the same engine the editor talks to
// over the network): selection, commands and what the menu allows.
#include <algorithm>
#include <filesystem>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/editor.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::client::testing;
using protocol::Role;
namespace req = hy::protocol::req;

namespace {

struct World
{
    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
};

/// An editor with its session; `step()` delivers what the engine sent.
struct Rig
{
    World &w;
    LoopbackTransport t;
    client::Session s;
    Editor ed;
    Rig(World &world, std::uint64_t id, Role role)
        : w(world)
        , t(world.hub, world.engine, id, role)
        , s(t, "loop")
        , ed(s)
    {
        step();
    }
    void step()
    {
        s.poll();
        ed.sync();
    }
    NodeId add(const char *text, float x = 0, float y = 0)
    {
        REQUIRE(ed.add_object(text, {x, y}));
        step();
        REQUIRE(ed.selection.size() == 1);
        return *ed.selection.begin();
    }
};

PortRef p(NodeId n, std::uint16_t port)
{
    return PortRef{n, port};
}

} // namespace

TEST_CASE("a new object is selected and a click in the palette steps diagonally", "[editor]")
{
    World w;
    Rig r(w, 1, Role::Editor);
    const NodeId a = r.add("metro 100", 10, 20);
    REQUIRE(r.s.snapshot.node(a)->pos == std::array<float, 2>{10, 20});
    r.ed.clear_selection(); // nothing selected: no autopatch
    REQUIRE(r.ed.add_from_palette("print", {500, 400}));
    r.step();
    const NodeId b = *r.ed.selection.begin();
    // 0.4 * 500, 0.35 * 400 in patch units: (200 - 40, 140 - 40)
    REQUIRE(r.s.snapshot.node(b)->pos == std::array<float, 2>{160, 100});
    r.ed.clear_selection();
    REQUIRE(r.ed.add_from_palette("print", {500, 400}));
    r.step();
    REQUIRE(r.s.snapshot.node(*r.ed.selection.begin())->pos == std::array<float, 2>{178, 126});
    // with metro selected: under it and connected (autopatch)
    r.ed.select_only(a);
    REQUIRE(r.ed.add_from_palette("print", {500, 400}));
    r.step();
    r.step();
    const NodeId c = *r.ed.selection.begin();
    REQUIRE(r.s.snapshot.node(c)->pos[0] == 10);
    REQUIRE(r.s.snapshot.node(c)->pos[1] > 20);
    REQUIRE(r.s.snapshot.connections.size() == 1);
}

TEST_CASE("selection: single, toggle, all, rubber band, connection", "[editor]")
{
    World w;
    Rig r(w, 1, Role::Editor);
    const NodeId a = r.add("metro 100", 0, 0);
    const NodeId b = r.add("print", 0, 100);
    const NodeId c = r.add("bang", 300, 300);
    r.ed.select_only(a);
    r.ed.toggle_selected(b);
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b});
    r.ed.toggle_selected(a);
    REQUIRE(r.ed.selection == std::set<NodeId>{b});
    r.ed.select_all();
    REQUIRE(r.ed.selection.size() == 3);
    // the screen rectangle around the first two nodes (view offset 40, 40)
    r.ed.select_in_rect({30, 30, 100, 200});
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b});
    r.ed.select_in_rect({330, 330, 10, 10}, true);
    REQUIRE(r.ed.selection == std::set<NodeId>{a, b, c});
    r.ed.connect(p(a, 0), p(b, 0));
    r.step();
    r.ed.select_connection(p(a, 0), p(b, 0));
    REQUIRE(r.ed.selection.empty());
    REQUIRE(r.ed.menu_state().connection_selected);
    REQUIRE(r.ed.delete_selection()); // deletes the connection, not nodes
    r.step();
    REQUIRE(r.s.snapshot.connections.empty());
    REQUIRE(r.s.snapshot.nodes.size() == 3);
    REQUIRE_FALSE(r.ed.selected_connection.has_value());
}

TEST_CASE("delete, move, undo and redo", "[editor]")
{
    World w;
    Rig r(w, 1, Role::Editor);
    const NodeId a = r.add("metro 100", 10, 10);
    const NodeId b = r.add("print", 10, 80);
    r.ed.selection = {a, b};
    REQUIRE(r.ed.move_selection({5, -5}));
    r.step();
    REQUIRE(r.s.snapshot.node(a)->pos == std::array<float, 2>{15, 5});
    REQUIRE(r.s.snapshot.node(b)->pos == std::array<float, 2>{15, 75});
    REQUIRE(r.ed.delete_selection());
    r.step();
    REQUIRE(r.s.snapshot.nodes.empty());
    REQUIRE(r.ed.selection.empty());
    REQUIRE_FALSE(r.ed.delete_selection()); // nothing selected
    REQUIRE(r.ed.undo());
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 2);
    REQUIRE(r.ed.redo());
    r.step();
    REQUIRE(r.s.snapshot.nodes.empty());
    REQUIRE_FALSE(r.ed.redo()); // the history knows there is nothing to redo
}

TEST_CASE("copy, paste, cut and duplicate select what they made", "[editor]")
{
    World w;
    Rig r(w, 1, Role::Editor);
    const NodeId a = r.add("metro 100", 10, 10);
    const NodeId b = r.add("counter", 10, 80);
    r.ed.connect(p(a, 0), p(b, 0));
    r.step();
    r.ed.selection = {a, b};
    REQUIRE(r.ed.copy());
    r.step();
    REQUIRE(r.s.clipboard.has_value());
    REQUIRE(r.ed.paste());
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 4);
    REQUIRE(r.ed.selection.size() == 2); // the pasted ones
    REQUIRE_FALSE(r.ed.selection.contains(a));
    REQUIRE(r.s.snapshot.connections.size() == 2);
    // duplicate: copy and paste in one go
    REQUIRE(r.ed.duplicate());
    r.step();
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 6);
    // cut removes and keeps the fragment
    r.ed.select_only(a);
    REQUIRE(r.ed.cut());
    r.step();
    REQUIRE(r.s.snapshot.node(a) == nullptr);
    REQUIRE(r.s.clipboard.has_value());
}

TEST_CASE("paste takes the system clipboard when the UI gives one", "[editor]")
{
    World w;
    Rig r(w, 1, Role::Editor);
    const NodeId a = r.add("float 1", 0, 0);
    r.ed.selection = {a};
    REQUIRE(r.ed.copy());
    r.step();
    REQUIRE(r.s.clipboard_serial == 1);
    // a fragment copied elsewhere (another window, another engine)
    Graph g;
    const NodeId m = g.add_node(NodeDef("metro", {Value::from(250)}));
    const std::string other = *fragment_json(g, std::vector{m});
    r.ed.clipboard_text = [&] { return std::optional<std::string>(other); };
    REQUIRE(r.ed.paste());
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 2);
    REQUIRE(std::ranges::any_of(r.s.snapshot.nodes,
                                [](const auto &n) { return n.text == "metro 250"; }));
    // nothing usable there: the session's own fragment
    r.ed.clipboard_text = [] { return std::optional<std::string>(); };
    REQUIRE(r.ed.paste());
    r.step();
    REQUIRE(r.s.snapshot.nodes.size() == 3);
}

TEST_CASE("encapsulating, entering and leaving a subpatch", "[editor]")
{
    World w;
    Rig r(w, 1, Role::Editor);
    const NodeId src = r.add("float 5", 0, 0);
    const NodeId plus = r.add("+ 10", 0, 60);
    const NodeId sink = r.add("float", 0, 120);
    r.ed.connect(p(src, 0), p(plus, 0));
    r.ed.connect(p(plus, 0), p(sink, 0));
    r.step();
    r.ed.select_only(plus);
    REQUIRE(r.ed.encapsulate_selection());
    r.step();
    REQUIRE(r.ed.selection.size() == 1);
    const NodeId sp = *r.ed.selection.begin();
    REQUIRE(r.ed.menu_state().selected_is_subpatch);
    REQUIRE(r.ed.open_subpatch());
    r.step();
    REQUIRE(r.s.snapshot.scope.size() == 1);
    REQUIRE(r.ed.menu_state().in_subpatch);
    REQUIRE_FALSE(r.ed.open_subpatch()); // nothing selected inside
    REQUIRE(r.ed.close_subpatch());
    r.step();
    REQUIRE(r.s.snapshot.scope.empty());
    REQUIRE(r.ed.selection == std::set<NodeId>{sp}); // the subpatch is selected again
    REQUIRE_FALSE(r.ed.close_subpatch());
}

TEST_CASE("a viewer and the run mode cannot edit", "[editor]")
{
    World w;
    Rig a(w, 1, Role::Editor);
    Rig v(w, 2, Role::Viewer);
    const NodeId n = a.add("bang", 0, 0);
    v.step();
    REQUIRE_FALSE(v.ed.add_object("print", {0, 0}));
    REQUIRE_FALSE(v.ed.undo());
    REQUIRE_FALSE(v.ed.save());
    v.ed.select_only(n);
    REQUIRE(v.ed.copy()); // looking and copying are allowed
    REQUIRE_FALSE(v.ed.delete_selection());
    REQUIRE_FALSE(v.ed.menu_state().can_edit);

    // run mode: the editor may not touch the canvas, and selection is dropped
    REQUIRE(a.ed.free());
    REQUIRE(a.ed.toggle_run_mode());
    REQUIRE(a.ed.selection.empty());
    REQUIRE_FALSE(a.ed.free());
    REQUIRE_FALSE(a.ed.add_object("print", {0, 0}));
    REQUIRE_FALSE(a.ed.copy());
    a.ed.select_all();
    REQUIRE(a.ed.selection.empty());
    REQUIRE_FALSE(a.ed.toggle_run_mode());
    REQUIRE(a.ed.add_object("print", {0, 0}));
}

TEST_CASE("focus centres the view on a node; reset zoom keeps the origin", "[editor]")
{
    World w;
    Rig r(w, 1, Role::Editor);
    const NodeId n = r.add("metro 100", 1000, 500);
    r.ed.clear_selection();
    r.ed.focus_node(n, {800, 600});
    REQUIRE(r.ed.selection == std::set<NodeId>{n});
    const Rect box = node_rect(*r.s.snapshot.node(n), r.ed.view);
    REQUIRE(std::fabs(box.x + box.w / 2 - 400) < 1e-3f);
    REQUIRE(std::fabs(box.y + box.h / 2 - 300) < 1e-3f);
    r.ed.view.zoom_at({0, 0}, 2.0f);
    r.ed.reset_zoom();
    REQUIRE(std::fabs(r.ed.view.zoom - 1.0f) < 1e-4f);
}

TEST_CASE("selections of vanished nodes are forgotten", "[editor]")
{
    World w;
    Rig a(w, 1, Role::Editor);
    Rig b(w, 2, Role::Viewer);
    const NodeId n = a.add("bang", 0, 0);
    b.step();
    b.ed.select_only(n);
    a.ed.selection = {n};
    a.ed.delete_selection();
    a.step();
    b.step();
    REQUIRE(b.ed.selection.empty());
}
