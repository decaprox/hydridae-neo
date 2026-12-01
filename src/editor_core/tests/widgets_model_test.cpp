// The widgets' ranges, number formats and gestures on exact numbers (06 §7).
#include <cmath>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/widgets_model.hpp"

using namespace hy;
using namespace hy::editor;

namespace {
bool near(double a, double b)
{
    return std::fabs(a - b) < 1e-9;
}
Value F(double d)
{
    return Value::from(d);
}
} // namespace

TEST_CASE("range, decimals, units and colours", "[widgets]")
{
    Attrs a;
    REQUIRE(widget_range(a, 0, 1) == std::pair{0.0, 1.0});
    a["min"] = Value::from(std::int64_t{5});
    a["max"] = Value::from(std::int64_t{2}); // max <= min
    REQUIRE(widget_range(a, 0, 1) == std::pair{5.0, 6.0});
    a["max"] = Value::from(std::int64_t{50});
    REQUIRE(widget_range(a, 0, 1) == std::pair{5.0, 50.0});

    Attrs b;
    REQUIRE(widget_decimals(b) == 3);
    b["int"] = Value::from(true);
    REQUIRE(widget_decimals(b) == 0);
    b["decimals"] = Value::from(std::int64_t{40});
    REQUIRE(widget_decimals(b) == 12);
    b["decimals"] = Value::from(std::int64_t{2});
    REQUIRE(widget_decimals(b) == 2);

    REQUIRE(fmt_num(3.14159, 2, "") == "3.14");
    REQUIRE(fmt_num(3.14159, 2, "V") == "3.14 V");
    REQUIRE(fmt_num(-0.5, 0, "") == "-0"); // printf rounding
    Attrs u;
    u["unit"] = Value::symbol("mV");
    REQUIRE(widget_unit(u) == "mV");
    REQUIRE(widget_unit(Attrs{}).empty());

    const Rgba dflt{1, 2, 3};
    Attrs c;
    REQUIRE(widget_color(c, dflt) == dflt);
    c["color"] = Value::symbol("red");
    REQUIRE(widget_color(c, dflt) == Rgba{230, 60, 60});
    c["color"] = Value::string("#10ff20");
    REQUIRE(widget_color(c, dflt) == Rgba{0x10, 0xff, 0x20});
    c["color"] = Value::symbol("mauve");
    REQUIRE(widget_color(c, dflt) == dflt);

    REQUIRE(mouse_driven("slider"));
    REQUIRE(mouse_driven("video"));
    REQUIRE_FALSE(mouse_driven("led"));
    REQUIRE_FALSE(mouse_driven("chart"));
}

TEST_CASE("a message box fires like a button", "[widgets]")
{
    const Rect r{100, 100, 60, 22};
    REQUIRE(mouse_driven("message"));
    WidgetGesture g("message", r, 1, {}, 0, Value::from(std::int64_t{0}), {110, 110});
    REQUIRE_FALSE(g.on_press().has_value());
    REQUIRE(g.on_release({110, 110}) == std::optional<Value>(Value::bang()));
}

TEST_CASE("a button sends a bang on a release inside without a drag", "[widgets]")
{
    const Rect r{100, 100, 30, 30};
    WidgetGesture g("button", r, 1, {}, 0, Value::from(std::int64_t{0}), {110, 110});
    REQUIRE_FALSE(g.on_press().has_value());
    REQUIRE(g.on_release({112, 112}) == std::optional<Value>(Value::bang()));
    WidgetGesture out("button", r, 1, {}, 0, Value::from(std::int64_t{0}), {110, 110});
    REQUIRE_FALSE(out.on_release({200, 200}).has_value()); // released outside
    WidgetGesture drag("button", r, 1, {}, 0, Value::from(std::int64_t{0}), {110, 110});
    drag.on_move({120, 125}, false);
    REQUIRE(drag.dragged());
    REQUIRE_FALSE(drag.on_release({118, 120}).has_value());
}

TEST_CASE("a toggle flips what the engine has", "[widgets]")
{
    const Rect r{0, 0, 24, 24};
    WidgetGesture off("toggle", r, 1, {}, 0, Value::from(false), {5, 5});
    REQUIRE(off.on_release({5, 5}) == std::optional<Value>(Value::from(true)));
    WidgetGesture on("toggle", r, 1, {}, 0, Value::from(true), {5, 5});
    REQUIRE(on.on_release({5, 5}) == std::optional<Value>(Value::from(false)));
}

TEST_CASE("a radio picks the row under the pointer", "[widgets]")
{
    const Rect r{0, 0, 110, 58}; // three items: 18 * 3 + 4
    const auto at = [&](float y) {
        WidgetGesture g("radio", r, 1, {}, 3, Value::from(std::int64_t{0}), {10, y});
        return g.on_release({10, y});
    };
    REQUIRE(at(5) == std::optional<Value>(Value::from(std::int64_t{0})));
    REQUIRE(at(25) == std::optional<Value>(Value::from(std::int64_t{1})));
    REQUIRE(at(50) == std::optional<Value>(Value::from(std::int64_t{2})));
    REQUIRE_FALSE(at(1).has_value()); // the margin above the first row
}

TEST_CASE("a slider follows the pointer along its axis", "[widgets]")
{
    Attrs a;
    a["min"] = Value::from(std::int64_t{0});
    a["max"] = Value::from(std::int64_t{10});
    const Rect h{0, 0, 144, 22}; // inner x from 2 to 142: 140 wide
    WidgetGesture g("slider", h, 1, a, 0, F(0), {72, 10});
    REQUIRE(near(g.on_press()->as_f64().value(), 5.0));
    REQUIRE(near(g.on_move({2, 10}, false)->as_f64().value(), 0.0));
    REQUIRE(near(g.on_move({500, 10}, false)->as_f64().value(), 10.0)); // clamped
    // vertical: from the bottom up
    const Rect v{0, 0, 24, 124};
    WidgetGesture gv("slider", v, 1, a, 0, F(0), {10, 122});
    REQUIRE(near(gv.on_press()->as_f64().value(), 0.0));
    REQUIRE(near(gv.on_move({10, 2}, false)->as_f64().value(), 10.0));
    // the orientation attribute wins over the proportions
    Attrs o = a;
    o["orient"] = Value::symbol("horizontal");
    WidgetGesture go("slider", v, 1, o, 0, F(0), {12, 10});
    REQUIRE(near(go.on_press()->as_f64().value(), 5.0)); // x = 12 of 2..22
}

TEST_CASE("a knob moves by the vertical drag, 150 px for the full range", "[widgets]")
{
    Attrs a;
    a["min"] = Value::from(std::int64_t{0});
    a["max"] = Value::from(std::int64_t{100});
    WidgetGesture g("knob", {0, 0, 50, 50}, 1, a, 0, F(50), {25, 100});
    REQUIRE(near(g.on_move({25, 25}, false)->as_f64().value(), 100.0)); // +75 px: +0.5
    REQUIRE(near(g.on_move({25, 175}, false)->as_f64().value(), 0.0));  // -75 px: -0.5
    REQUIRE(near(g.on_move({25, 70}, false)->as_f64().value(), 70.0));  // +30 px: +0.2
    WidgetGesture z("knob", {0, 0, 50, 50}, 2.0f, a, 0, F(0), {25, 100});
    REQUIRE(near(z.on_move({25, 0}, false)->as_f64().value(), 100.0 * 100.0 / 300.0)); // zoom 2
}

TEST_CASE("a number box changes by the drag, finer with shift", "[widgets]")
{
    Attrs a;
    a["min"] = Value::from(std::int64_t{0});
    a["max"] = Value::from(std::int64_t{200}); // step (200 - 0) / 200 = 1
    WidgetGesture g("number", {0, 0, 80, 22}, 1, a, 0, F(10), {40, 100});
    REQUIRE_FALSE(g.on_move({40, 98}, false).has_value()); // 2 px: still a click
    REQUIRE(near(g.on_move({40, 90}, false)->as_f64().value(), 20.0));
    REQUIRE(near(g.on_move({40, 90}, true)->as_f64().value(), 11.0)); // k = 0.1
    Attrs i;
    i["int"] = Value::from(true);
    WidgetGesture gi("number", {0, 0, 80, 22}, 1, i, 0, F(0), {40, 100});
    REQUIRE(near(gi.on_move({40, 95}, false)->as_f64().value(), 5.0)); // step 1 with @int
    WidgetGesture gf("number", {0, 0, 80, 22}, 1, {}, 0, F(0), {40, 100});
    REQUIRE(near(gf.on_move({40, 50}, false)->as_f64().value(), 0.5)); // default step 0.01
    Attrs s;
    s["step"] = Value::from(0.5);
    WidgetGesture gs("number", {0, 0, 80, 22}, 1, s, 0, F(0), {40, 100});
    REQUIRE(near(gs.on_move({40, 96}, false)->as_f64().value(), 2.0));
}
