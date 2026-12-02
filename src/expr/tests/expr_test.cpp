// Port of the tests of rust:crates/hy-expr/src/lib.rs.
#include <cmath>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/expr/expr.hpp"

using namespace hy::expr;

namespace {

double ev(const char *src, std::vector<double> inputs = {})
{
    auto e = Expr::compile(src);
    REQUIRE(e.has_value());
    return e->eval(inputs);
}

using Names = std::vector<std::string>;

} // namespace

TEST_CASE("precedence and associativity", "[expr]")
{
    REQUIRE(ev("1 + 2 * 3") == 7.0);
    REQUIRE(ev("(1 + 2) * 3") == 9.0);
    REQUIRE(ev("2 ^ 3 ^ 2") == 512.0);
    REQUIRE(ev("-2 ^ 2") == -4.0);
    REQUIRE(ev("2 ** 3") == 8.0);
    REQUIRE(ev("10 - 4 - 3") == 3.0);
    REQUIRE(ev("7 % 4") == 3.0);
    REQUIRE(ev("1 < 2 && 3 >= 3") == 1.0);
    REQUIRE(ev("!(1 == 1) || 0") == 0.0);
    REQUIRE(ev("1 > 2 ? 10 : 20") == 20.0);
    REQUIRE(ev("1.5e3 + .5") == 1500.5);
    REQUIRE(ev("2 ^ -1") == 0.5);
    REQUIRE(ev("1 > 0 ? 1 : 0 ? 5 : 6") == 1.0); // conditional is right-associative
}

TEST_CASE("functions and constants", "[expr]")
{
    REQUIRE(std::fabs(ev("sin(pi / 2)") - 1.0) < 1e-12);
    REQUIRE(ev("max(1, 5, 3)") == 5.0);
    REQUIRE(ev("min(4)") == 4.0);
    REQUIRE(ev("clamp(15, 0, 10)") == 10.0);
    REQUIRE(ev("lerp(0, 10, 0.25)") == 2.5);
    REQUIRE(ev("hypot(3, 4)") == 5.0);
    REQUIRE(std::fabs(ev("db(10)") - 20.0) < 1e-12);
    REQUIRE(ev("round(-2.5)") == -3.0); // away from zero
    REQUIRE(ev("frac(-1.25)") == -0.25);
    REQUIRE(ev("sign(-3)") == -1.0);
    REQUIRE(ev("step(1, 2)") == 1.0);
    REQUIRE(ev("fmod(7, 4)") == 3.0);
    REQUIRE(std::isinf(ev("inf")));
    REQUIRE(std::isnan(ev("nan")));
    REQUIRE(std::fabs(ev("deg(pi)") - 180.0) < 1e-12);
    REQUIRE(functions().size() == 36);
}

TEST_CASE("named and dollar inputs", "[expr]")
{
    auto e = Expr::compile("a * x + b");
    REQUIRE(e.has_value());
    REQUIRE(e->inputs() == Names{"a", "x", "b"});
    REQUIRE(e->eval(std::vector<double>{2.0, 3.0, 1.0}) == 7.0);

    e = Expr::compile("$f2 - $i1 + k");
    REQUIRE(e.has_value());
    REQUIRE(e->inputs() == Names{"$1", "$2", "k"});
    REQUIRE(e->eval(std::vector<double>{1.0, 10.0, 100.0}) == 109.0);

    const Names order{"x"};
    e = Expr::compile("a * x + b", order);
    REQUIRE(e.has_value());
    REQUIRE(e->inputs() == Names{"x", "a", "b"});
    REQUIRE(e->eval(std::vector<double>{1.0, 2.0}) == 2.0); // missing inputs are 0
}

TEST_CASE("errors have positions", "[expr]")
{
    const auto e = Expr::compile("1 + * 2");
    REQUIRE(!e.has_value());
    REQUIRE(e.error().pos == 4);
    REQUIRE(e.error().message == "unexpected `*`");
    REQUIRE(e.error().to_string() == "unexpected `*` (at 4)");
    REQUIRE(Expr::compile("foo(1)").error().message.contains("unknown function"));
    REQUIRE(Expr::compile("sin(1, 2)").error().message.contains("1 argument"));
    REQUIRE(Expr::compile("min()").error().message == "`min` needs at least one argument");
    REQUIRE(!Expr::compile("(1 + 2"));
    REQUIRE(Expr::compile("1 2").error().message == "unexpected number 2 after the expression");
    REQUIRE(!Expr::compile(""));
    REQUIRE(Expr::compile("$0").error().message == "expected `$1`, `$f1` or `$i1`");
    REQUIRE(Expr::compile("1 @ 2").error().message == "unexpected `@`");
    REQUIRE(Expr::compile("1.2.3").error().message == "bad number `1.2.3`");
}

TEST_CASE("programs", "[expr]")
{
    const char *src =
        "# power and resistance\np = v * i\n_r = v / i\nr = _r > 1000 ? 1000 : _r; ok = r < 1000";
    auto p = Program::compile(src);
    REQUIRE(p.has_value());
    REQUIRE(p->inputs() == Names{"v", "i"});
    REQUIRE(p->outputs() == Names{"p", "r", "ok"});
    REQUIRE(p->eval(std::vector<double>{10.0, 2.0}) == std::vector<double>{20.0, 5.0, 1.0});
    REQUIRE(p->eval(std::vector<double>{10.0, 0.001}) == std::vector<double>{0.01, 1000.0, 0.0});

    // reassignment and reading own previous value inside the run
    p = Program::compile("y = x\ny = y * 2");
    REQUIRE(p.has_value());
    REQUIRE(p->outputs() == Names{"y"});
    REQUIRE(p->eval(std::vector<double>{3.0}) == std::vector<double>{6.0});

    REQUIRE(Program::compile("x + 1").error().message == "expected `name = expression`");
    REQUIRE(Program::compile("  # nothing").error().message ==
            "empty formula: write `name = expression` lines");
}

TEST_CASE("syntax for display", "[expr]")
{
    using K = Syntax::Kind;
    // constants keep their names, numbers their spelling, the tree its shape
    const auto s = parse_syntax("2.50 * pi ^ -x + 1e-3");
    REQUIRE(s.has_value());
    REQUIRE(s->kind == K::Binary);
    REQUIRE(s->text == "+");
    const Syntax &mul = s->kids[0];
    REQUIRE(mul.text == "*");
    REQUIRE(mul.kids[0] == Syntax{K::Num, "2.50", {}});
    const Syntax &pow = mul.kids[1];
    REQUIRE(pow.text == "^");
    REQUIRE(pow.kids[0] == Syntax{K::Var, "pi", {}});
    REQUIRE(pow.kids[1].kind == K::Unary);
    REQUIRE(s->kids[1] == Syntax{K::Num, "1e-3", {}});

    const auto lines = parse_statements("# comment\ny = x > 0 ? sqrt(x) : 0; z = foo(y)");
    REQUIRE(lines.has_value());
    REQUIRE(lines->size() == 2);
    REQUIRE((*lines)[0].target == "y");
    REQUIRE((*lines)[0].value.kind == K::Cond);
    REQUIRE((*lines)[1].value == Syntax{K::Call, "foo", {Syntax{K::Var, "y", {}}}});
    REQUIRE(parse_statements("x + 1").error().message == "expected `name = expression`");
    REQUIRE(!parse_syntax("(1 + 2"));
}
