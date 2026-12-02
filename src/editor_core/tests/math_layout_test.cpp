#include "catch_amalgamated.hpp"
#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/math_layout.hpp"

using namespace hy;
using namespace hy::editor;

namespace {

bool has_run(const MathLayout &m, std::string_view text)
{
    for (const MathRun &r : m.runs)
        if (r.text == text)
            return true;
    return false;
}

} // namespace

TEST_CASE("math: a fraction stacks, a power is raised and smaller")
{
    const auto frac = typeset_statements("y = a / b");
    REQUIRE(frac);
    REQUIRE(frac->rules.size() == 1); // the bar
    const auto line = typeset_statements("y = a + b");
    REQUIRE(frac->h > line->h);

    const auto pow = typeset_statements("y = x^2");
    const MathRun *base = nullptr, *exp = nullptr;
    for (const MathRun &r : pow->runs) {
        if (r.text == "x")
            base = &r;
        if (r.text == "2")
            exp = &r;
    }
    REQUIRE(base);
    REQUIRE(exp);
    REQUIRE(exp->y < base->y);
    REQUIRE(exp->size < base->size);
}

TEST_CASE("math: names, operators and functions")
{
    const auto m = typeset_statements("y = alpha * x_1 - pi; z = a <= b; w = sin(t) * sqrt(2)");
    REQUIRE(m);
    for (const char *t : {"α", "x", "1", "−", "π", "≤", "sin", "2"})
        REQUIRE(has_run(*m, t));
    REQUIRE(m->rules.size() >= 4); // the radical
    // the `=` of every line in one column
    std::vector<float> eq;
    for (const MathRun &r : m->runs)
        if (r.text == "=")
            eq.push_back(r.x);
    REQUIRE(eq.size() == 3);
    REQUIRE(eq[0] == eq[1]);
    REQUIRE(eq[1] == eq[2]);
}

TEST_CASE("math: brackets only where the tree needs them")
{
    const auto count = [](std::string_view code) {
        return typeset_statements(code)->delims.size();
    };
    REQUIRE(count("y = a + b * c") == 0);
    REQUIRE(count("y = (a + b) * c") == 2);
    REQUIRE(count("y = a - (b - c)") == 2);
    REQUIRE(count("y = a - b - c") == 0);
    REQUIRE(count("y = (a + b) / c") == 0); // the fraction groups it
    REQUIRE(count("y = (a / b) ^ 2") == 2);
    REQUIRE(count("y = abs(x)") == 2);
    REQUIRE(count("y = x > 0 ? 1 : 0") == 1); // the brace of the cases
}

TEST_CASE("math: the formula box takes the size of its math")
{
    protocol::NodeView n;
    n.ty = "formula";
    n.text = "formula";
    n.attrs["code"] = Value::list({Value::string("y = (a + b) / 2"), Value::string("z = y^2")});
    const View v;
    const auto m = formula_layout(n);
    REQUIRE(m);
    const Rect r = node_rect(n, v);
    REQUIRE(r.w >= m->w * math_em);
    REQUIRE(r.h >= m->h * math_em);
    REQUIRE(r.h > node_h);

    n.error = "boom"; // an error shows the plain box with its text
    REQUIRE_FALSE(formula_layout(n));
    REQUIRE(node_rect(n, v).h == node_h);
    n.error.reset();
    n.attrs["code"] = Value::list({Value::string("y = (")});
    REQUIRE_FALSE(formula_layout(n));
    n.ty = "expr";
    REQUIRE_FALSE(formula_layout(n));
}
