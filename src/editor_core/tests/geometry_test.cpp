// The normative geometry of 06 §4-5 and §7, on exact numbers.
#include <cmath>
#include <initializer_list>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/geometry.hpp"

using namespace hy;
using namespace hy::editor;
using protocol::NodeView;

namespace {

NodeView node(const std::string &text, std::size_t in, std::size_t out, float x = 0, float y = 0)
{
    NodeView n;
    n.id = NodeId{1};
    n.text = text;
    n.ty = text.substr(0, text.find(' '));
    n.pos = {x, y};
    for (std::size_t i = 0; i < in; ++i)
        n.ports.inlets.push_back(PortSpec{"i", PortType::Any, i == 0, ""});
    for (std::size_t i = 0; i < out; ++i)
        n.ports.outlets.push_back(PortSpec{"o", PortType::Any, false, ""});
    return n;
}

bool near(float a, float b)
{
    return std::fabs(a - b) < 1e-3f;
}

} // namespace

TEST_CASE("the view maps both ways and zooms around the cursor", "[geometry]")
{
    View v;
    REQUIRE(v.offset == Vec2{40, 40});
    REQUIRE(v.to_screen({10, 20}) == Vec2{50, 60});
    REQUIRE(v.to_patch({50, 60}) == Vec2{10, 20});
    const Vec2 anchor{200, 100};
    const Vec2 under = v.to_patch(anchor);
    v.zoom_at(anchor, 2.0f);
    REQUIRE(near(v.zoom, 2.0f));
    const Vec2 after = v.to_screen(under);
    REQUIRE(near(after.x, anchor.x));
    REQUIRE(near(after.y, anchor.y));
    v.zoom_at(anchor, 100.0f);
    REQUIRE(v.zoom == max_zoom);
    v.zoom_at(anchor, 0.0001f);
    REQUIRE(v.zoom == min_zoom);
}

TEST_CASE("the width of a box follows the text, the ports and the minimum", "[geometry]")
{
    const View v{{0, 0}, 1.0f};
    // 9 chars * 0.6 * 12 + 2 * 6 = 76.8
    REQUIRE(near(node_rect(node("metro 100", 1, 1), v).w, 76.8f));
    REQUIRE(near(node_rect(node("metro 100", 1, 1), v).h, 20));
    // short text: the 30 minimum
    REQUIRE(near(node_rect(node("+", 2, 1), v).w, 36)); // 2 ports * 18 wins over 30
    REQUIRE(near(node_rect(node("f", 1, 1), v).w, 30));
    // many ports
    REQUIRE(near(node_rect(node("pack", 6, 1), v).w, 108));
    // zoom scales everything; the text width is measured in the scaled font
    const View z{{0, 0}, 2.0f};
    REQUIRE(near(node_rect(node("metro 100", 1, 1), z).w, 153.6f));
    // a code point counts once
    REQUIRE(near(mono_width("привет", 10), 36));
}

TEST_CASE("ports are spread along the box", "[geometry]")
{
    const Rect r{100, 50, 108, 20};
    REQUIRE(inlet_pos(r, 0, 1, 1.0f) == Vec2{104.5f, 50}); // one port: at the left edge
    REQUIRE(inlet_pos(r, 0, 6, 1.0f) == Vec2{104.5f, 50});
    REQUIRE(near(inlet_pos(r, 5, 6, 1.0f).x, 100 + 108 - 4.5f));
    REQUIRE(near(inlet_pos(r, 1, 3, 1.0f).x, 154));
    REQUIRE(outlet_pos(r, 0, 2, 1.0f).y == 70); // outlets on the bottom edge
}

TEST_CASE("widgets use their own size, @size and the ports", "[geometry]")
{
    NodeView s = node("slider", 2, 1);
    s.widget = "slider";
    const View v{{0, 0}, 1.0f};
    REQUIRE(node_rect(s, v) == Rect{0, 0, 140, 22});
    s.attrs["orient"] = Value::symbol("vertical");
    REQUIRE(node_rect(s, v) == Rect{0, 0, 36, 120}); // 2 ports * 18 > 24
    s.attrs["size"] = Value::list({Value::from(200), Value::from(5)});
    REQUIRE(node_rect(s, v) == Rect{0, 0, 200, 10}); // at least 10x10
    NodeView r = node("radio a b c", 1, 2);
    r.widget = "radio";
    r.args = {Value::symbol("a"), Value::symbol("b"), Value::symbol("c")};
    REQUIRE(widget_size(r) == Vec2{110, 58});
    NodeView b = node("bar", 1, 0);
    b.widget = "bar";
    REQUIRE(widget_size(b) == Vec2{22, 100});
    b.attrs["orient"] = Value::symbol("horizontal");
    REQUIRE(widget_size(b) == Vec2{120, 20});
    REQUIRE(widget_default_size("print", {}, {}) == Vec2{0, 0});
    REQUIRE(widget_default_size("video", {}, {}) == Vec2{320, 240});
    REQUIRE(widget_default_size("chart", {}, {}) == Vec2{300, 150});
}

TEST_CASE("a connection is an orthogonal polyline", "[geometry]")
{
    // straight down
    auto r = route({100, 20}, {100, 100}, 0.5f, 0, 1.0f);
    REQUIRE(r == std::vector<Vec2>{{100, 20}, {100, 100}});
    // down, across, down at the middle
    r = route({100, 20}, {200, 100}, 0.5f, 0, 1.0f);
    REQUIRE(r == std::vector<Vec2>{{100, 20}, {100, 60}, {200, 60}, {200, 100}});
    // the turn is kept 10 units from both ends
    r = route({100, 20}, {200, 100}, 0.01f, 0, 1.0f);
    REQUIRE(near(r[1].y, 30));
    r = route({100, 20}, {200, 100}, 0.99f, 0, 1.0f);
    REQUIRE(near(r[1].y, 90));
    // feedback: five segments around the left side
    r = route({100, 100}, {120, 90}, 0.5f, 80, 1.0f);
    REQUIRE(r.size() == 6);
    REQUIRE(r[1] == Vec2{100, 110});
    REQUIRE(r[2] == Vec2{70, 110});
    REQUIRE(r[3] == Vec2{70, 80});
    REQUIRE(r[4] == Vec2{120, 80});
    REQUIRE(r[5] == Vec2{120, 90});
    // distance to the nearest segment
    const auto p = route({100, 20}, {200, 100}, 0.5f, 0, 1.0f);
    REQUIRE(near(distance_to_route({150, 63}, p), 3));
    REQUIRE(near(distance_to_route({100, 10}, p), 10));
}

TEST_CASE("a connection goes around the boxes it does not connect", "[geometry]")
{
    const auto crosses = [](const std::vector<Vec2> &r, const Rect &box) {
        for (std::size_t i = 0; i + 1 < r.size(); ++i) {
            const float x0 = std::min(r[i].x, r[i + 1].x), x1 = std::max(r[i].x, r[i + 1].x);
            const float y0 = std::min(r[i].y, r[i + 1].y), y1 = std::max(r[i].y, r[i + 1].y);
            if (x1 > box.x && x0 < box.right() && y1 > box.y && y0 < box.bottom())
                return true;
        }
        return false;
    };
    // nothing in the way: the plain route
    REQUIRE(route_around({100, 20}, {200, 200}, 0.5f, 0, 1.0f, {{400, 50, 60, 20}}) ==
            route({100, 20}, {200, 200}, 0.5f, 0, 1.0f));
    // a box on the horizontal run: the run goes above or below it, nearest the middle
    const Rect mid{120, 100, 60, 20};
    auto r = route_around({100, 20}, {200, 200}, 0.5f, 0, 1.0f, {mid});
    REQUIRE(r.size() == 4);
    REQUIRE(!crosses(r, mid));
    REQUIRE((near(r[1].y, 90) || near(r[1].y, 130)));
    // a box right under the outlet, over the whole height: around it, beside
    const Rect wall{60, 40, 80, 140};
    r = route_around({100, 20}, {100, 200}, 0.5f, 0, 1.0f, {wall});
    REQUIRE(!crosses(r, wall));
    REQUIRE(r.front() == Vec2{100, 20});
    REQUIRE(r.back() == Vec2{100, 200});
    // a feedback wire past a box on its left side goes around that box too
    const Rect left{40, 70, 40, 30};
    r = route_around({100, 100}, {120, 90}, 0.5f, 80, 1.0f, {left});
    REQUIRE(!crosses(r, left));
}

TEST_CASE("the branches of one outlet turn at different heights", "[geometry]")
{
    REQUIRE(fan_out_fractions(100, {200}) == std::vector<float>{0.5f});
    // two to the right: the farther turns first
    auto f = fan_out_fractions(100, {150, 300});
    REQUIRE(near(f[0], 0.65f));
    REQUIRE(near(f[1], 0.35f));
    // three to the right
    f = fan_out_fractions(100, {150, 300, 200});
    REQUIRE(near(f[1], 0.35f));
    REQUIRE(near(f[2], 0.50f));
    REQUIRE(near(f[0], 0.65f));
    // to different sides: 0.5 each (one on each side)
    f = fan_out_fractions(100, {20, 180});
    REQUIRE(near(f[0], 0.5f));
    REQUIRE(near(f[1], 0.5f));
    // straight down is not a side
    REQUIRE(near(fan_out_fractions(100, {100, 150})[0], 0.5f));
}

TEST_CASE("hit testing goes from the top: ports first by distance, nodes by the box", "[geometry]")
{
    const View v{{0, 0}, 1.0f};
    std::vector<NodeView> nodes{node("metro 100", 1, 1, 10, 10), node("print", 1, 0, 10, 80)};
    // the outlet of the first node: bottom-left of its box (10 + 4.5, 30)
    const auto out = hit_port(nodes, v, {14, 33});
    REQUIRE(out.has_value());
    REQUIRE(out->node_index == 0);
    REQUIRE(out->is_outlet);
    REQUIRE_FALSE(hit_port(nodes, v, {14, 60}).has_value());
    // the catching area is wider than the mark: 9 px beside, 8 px below an outlet
    REQUIRE(hit_port(nodes, v, {14.5f + 9, 38}).has_value());
    REQUIRE_FALSE(hit_port(nodes, v, {14.5f + 11, 30}).has_value());
    REQUIRE_FALSE(hit_port(nodes, v, {14.5f, 40}).has_value());
    const auto in = hit_port(nodes, v, {16, 80});
    REQUIRE(in.has_value());
    REQUIRE(in->node_index == 1);
    REQUIRE_FALSE(in->is_outlet);
    REQUIRE(hit_node(nodes, v, {30, 20}) == std::optional<std::size_t>(0));
    REQUIRE(hit_node(nodes, v, {30, 90}) == std::optional<std::size_t>(1));
    REQUIRE_FALSE(hit_node(nodes, v, {300, 300}).has_value());
    // overlapping boxes: the later one is on top
    nodes.push_back(node("float", 1, 1, 10, 10));
    REQUIRE(hit_node(nodes, v, {30, 20}) == std::optional<std::size_t>(2));
}

TEST_CASE("port types fall into colour classes: similar types share a colour", "[geometry]")
{
    const auto all_are = [](std::initializer_list<PortType> types, PortClass c) {
        for (const PortType t : types)
            REQUIRE(port_class(t) == c);
    };
    all_are({PortType::Int, PortType::Float, PortType::Number, PortType::Quantity},
            PortClass::Number);
    all_are({PortType::Bang}, PortClass::Bang);
    all_are({PortType::Bool}, PortClass::Bool);
    all_are({PortType::Symbol, PortType::String}, PortClass::Text);
    all_are({PortType::List, PortType::Dict}, PortClass::List);
    all_are(
        {PortType::Array, PortType::Waveform, PortType::Digital, PortType::Image, PortType::Bytes},
        PortClass::Array);
    all_are({PortType::Error}, PortClass::Error);
    all_are({PortType::Any, PortType::Timestamp}, PortClass::Any);
}

TEST_CASE("a note lies under every other object", "[geometry]")
{
    View v;
    v.offset = {0, 0};
    NodeView note = node("note", 0, 0, 0, 0);
    note.widget = "note";
    NodeView slider = node("slider", 0, 0, 20, 20);
    slider.widget = "slider";
    // the note comes later in the list (it would be on top), and still loses to the slider
    const std::vector<NodeView> nodes = {slider, note};
    REQUIRE(is_underlay(note));
    REQUIRE_FALSE(is_underlay(slider));
    REQUIRE(hit_node(nodes, v, {30, 30}) == std::optional<std::size_t>(0)); // both: the slider
    REQUIRE(hit_node(nodes, v, {5, 5}) == std::optional<std::size_t>(1));   // only the note
    REQUIRE(widget_size(note).x > 0);
}

TEST_CASE("a port tooltip names the kind, the index, the name and the type", "[geometry]")
{
    NodeView n = node("metro 100", 2, 1);
    n.ports.inlets[0] = PortSpec{"on", PortType::Bool, true, "start or stop"};
    n.ports.inlets[1] = PortSpec{"interval", PortType::Float, false, ""};
    n.ports.outlets[0] = PortSpec{"tick", PortType::Bang, false, "each beat"};
    REQUIRE(port_tooltip(n, {0, false, 0}) == "hot inlet 0: on (bool)\nstart or stop");
    REQUIRE(port_tooltip(n, {0, false, 1}) == "cold inlet 1: interval (float)");
    REQUIRE(port_tooltip(n, {0, true, 0}) == "outlet 0: tick (bang)\neach beat");
    REQUIRE(port_tooltip(n, {0, true, 5}).empty());
}

TEST_CASE("a dimension line: arrows on the ends, ticks across, the number beside", "[geometry]")
{
    const DimensionLine h = dimension_line({100, 50}, {40, 50}); // the ends are put in order
    REQUIRE_FALSE(h.vertical);
    REQUIRE(h.a == Vec2{40, 50});
    REQUIRE(h.b == Vec2{100, 50});
    REQUIRE(h.arrows);
    // the tip lies on the extension tick, the arrow points outwards: 6 long, 4.4 wide
    REQUIRE(h.arrow[0][0] == h.a);
    REQUIRE(h.arrow[0][1] == Vec2{46, 50 - 2.2f});
    REQUIRE(h.arrow[0][2] == Vec2{46, 50 + 2.2f});
    REQUIRE(h.arrow[1][0] == h.b);
    REQUIRE(h.arrow[1][1] == Vec2{94, 50 - 2.2f});
    REQUIRE(h.tick[0] == std::array<Vec2, 2>{Vec2{40, 46}, Vec2{40, 54}});
    REQUIRE(h.label == Vec2{70, 45}); // 5 px above the line

    const DimensionLine v = dimension_line({10, 20}, {10, 80});
    REQUIRE(v.vertical);
    REQUIRE(v.arrow[0][1] == Vec2{10 - 2.2f, 26});
    REQUIRE(v.tick[1] == std::array<Vec2, 2>{Vec2{6, 80}, Vec2{14, 80}});
    REQUIRE(v.label == Vec2{5, 50}); // to the left of the line

    REQUIRE_FALSE(dimension_line({0, 0}, {20, 0}).arrows); // too short for arrows inside
}

TEST_CASE("the dimensions of an object lie under it and beside it, and stay in the view",
          "[geometry]")
{
    const Rect view{0, 0, 400, 300};
    const ObjectDimensions d = object_dimensions({100, 100, 84, 40}, view);
    REQUIRE(d.width.a == Vec2{100, 156});
    REQUIRE(d.width.b == Vec2{184, 156});
    REQUIRE(d.height.a == Vec2{200, 100});
    REQUIRE(d.height.b == Vec2{200, 140});
    // at the lower right corner of the view both go to the other side
    const ObjectDimensions e = object_dimensions({340, 260, 50, 30}, view);
    REQUIRE(e.width.a.y == 244);
    REQUIRE(e.height.a.x == 324);
    // a note keeps further from its side markers
    REQUIRE(object_dimensions({100, 100, 84, 40}, view, 50, 26).width.a.y == 190);
    REQUIRE(object_dimensions({100, 100, 84, 40}, view, 50, 26).height.a.x == 210);
}

TEST_CASE("a level wire hops over an upright one", "[geometry]")
{
    const std::vector<Vec2> level{{0, 50}, {200, 50}};
    const std::vector<Vec2> upright{{100, 0}, {100, 100}};
    const auto hops = wire_hops({level, upright});
    REQUIRE(hops.size() == 2);
    REQUIRE(hops[0] == std::vector<Hop>{{0, {100, 50}}});
    REQUIRE(hops[1].empty()); // the upright wire goes on unbroken

    // walking from right to left the hops come in that order
    const std::vector<Vec2> back{{200, 50}, {0, 50}};
    const std::vector<Vec2> other{{40, 0}, {40, 100}};
    const auto two = wire_hops({back, upright, other});
    REQUIRE(two[0] == std::vector<Hop>{{0, {100, 50}}, {0, {40, 50}}});

    // no hop where the runs only touch: a corner, an end, a branch point, next to the end
    REQUIRE(wire_hops({level, {{100, 50}, {100, 100}}})[0].empty());
    REQUIRE(wire_hops({level, {{100, 0}, {100, 50}, {150, 50}}})[0].empty());
    REQUIRE(wire_hops({level, {{4, 0}, {4, 100}}})[0].empty());
    // a wire does not hop over itself
    REQUIRE(wire_hops({{{0, 50}, {200, 50}, {100, 50}, {100, 0}, {100, 100}}})[0].empty());
    // two uprights closer than the arcs: one arc
    REQUIRE(wire_hops({level, upright, {{105, 0}, {105, 100}}})[0].size() == 1);
}
