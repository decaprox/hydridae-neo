// Behaviour tests of the standard nodes on a virtual clock: a port of the relevant tests of
// rust:crates/hy-nodes-std/tests/nodes.rs, for the nodes that exist so far (M2-08).
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using hy::testing::Harness;
using Lines = std::vector<std::string>;

namespace {

Harness h()
{
    return Harness(nodes_std::make_registry());
}
Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}
std::vector<Value> ints(std::initializer_list<std::int64_t> v)
{
    std::vector<Value> out;
    for (const auto x : v)
        out.push_back(I(x));
    return out;
}
using Times = std::vector<double>;

} // namespace

TEST_CASE("every node has docs and can be created with defaults", "[nodes]")
{
    const Registry reg = nodes_std::make_registry();
    const std::vector<std::string> needs_args{"select", "value", "clone"};
    std::size_t checked = 0;
    for (const NodeDoc *doc : reg.docs()) {
        REQUIRE_FALSE(doc->description.empty());
        REQUIRE_FALSE(doc->category.empty());
        if (std::ranges::find(needs_args, doc->name) != needs_args.end())
            continue;
        INFO(doc->name);
        const auto created = reg.get(doc->name)->create({}, {});
        REQUIRE(created.has_value());
        ++checked;
    }
    REQUIRE(checked >= 25);
}

TEST_CASE("the registry has the expected names and aliases", "[nodes]")
{
    const Registry reg = nodes_std::make_registry();
    for (const char *n :
         {"print", "bang",  "b",     "loadbang", "metro", "delay", "del",     "counter", "+",
          "-",     "*",     "/",     "%",        "pow",   "min",   "max",     "==",      "!=",
          "<",     ">",     "<=",    ">=",       "&&",    "||",    "trigger", "t",       "select",
          "sel",   "send",  "s",     "receive",  "r",     "value", "v",       "inlet",   "outlet",
          "p",     "clone", "float", "f",        "int",   "i"})
        REQUIRE(reg.get(n) != nullptr);
    REQUIRE(reg.get("t") == reg.get("trigger"));
    REQUIRE(reg.get("f") == reg.get("float"));
    REQUIRE(reg.get("nope") == nullptr);
}

TEST_CASE("print posts with prefix", "[nodes][io]")
{
    Harness hh = h();
    const NodeId p = hh.add("print volts");
    hh.send(p, 0, F(1.5));
    hh.send(p, 0, Value::list({Value::symbol("set"), I(2)}));
    hh.send(p, 0, Value::string("a b"));
    REQUIRE(hh.logs() == Lines{"volts: 1.5", "volts: set 2", "volts: \"a b\""});
    const NodeId d = hh.add("print");
    hh.send(d, 0, Value::bang());
    REQUIRE(hh.logs() == Lines{"print: bang"});
}

TEST_CASE("bang converts anything; loadbang fires on start and on input", "[nodes][io]")
{
    Harness hh = h();
    const NodeId b = hh.add("bang");
    const auto bo = hh.probe(b, 0);
    hh.send(b, 0, I(5));
    hh.send(b, 0, Value::symbol("x"));
    REQUIRE(bo.take() == std::vector<Value>{Value::bang(), Value::bang()});
    // the probe is attached after creation, so trigger it again manually
    const NodeId lb = hh.add("loadbang");
    const auto out = hh.probe(lb, 0);
    hh.send(lb, 0, I(1));
    REQUIRE(out.take() == std::vector<Value>{Value::bang()});
}

TEST_CASE("metro ticks on logical time and stops", "[nodes][time]")
{
    Harness hh = h();
    const NodeId m = hh.add("metro 100");
    const auto out = hh.probe(m, 0);
    hh.bang(m);
    hh.advance_ms(350);
    REQUIRE(out.times_ms() == Times{0.0, 100.0, 200.0, 300.0});
    out.take();
    hh.send(m, 1, I(50)); // the new interval applies from the next tick
    hh.advance_ms(100);   // -> 450: a tick at 400 (old schedule), then 450
    REQUIRE(out.times_ms() == Times{400.0, 450.0});
    hh.send(m, 0, Value::symbol("stop"));
    out.take();
    hh.advance_ms(500);
    REQUIRE(out.values().empty());
}

TEST_CASE("metro autostart", "[nodes][time]")
{
    Harness hh = h();
    const NodeId m = hh.add("metro 10 @autostart");
    const auto out = hh.probe(m, 0);
    hh.advance_ms(35);
    REQUIRE(out.times_ms() == Times{10.0, 20.0, 30.0});
}

TEST_CASE("metro: control values, errors and the minimum period", "[nodes][time]")
{
    Harness hh = h();
    const NodeId m = hh.add("metro 10");
    const auto out = hh.probe(m, 0);
    hh.send(m, 0, I(1)); // a non-zero number starts
    hh.advance_ms(25);
    REQUIRE(out.times_ms() == Times{0.0, 10.0, 20.0});
    hh.send(m, 0, I(0)); // zero stops
    out.take();
    hh.advance_ms(100);
    REQUIRE(out.values().empty());
    hh.send(m, 0, Value::symbol("start"));
    REQUIRE(out.len() == 1);
    hh.send(m, 0, Value::symbol("what"));
    REQUIRE(*hh.error(m) == "expected bang, start, stop or a number, got `what`");
    hh.send(m, 1, Value::symbol("x"));
    // a Symbol cannot reach the node: the Number inlet refuses it first (engine, 03 §5)
    REQUIRE(*hh.error(m) == "inlet 1 `interval` expects number, got symbol");
    // a bad argument
    const NodeId bad = hh.add("metro abc");
    REQUIRE(*hh.error(bad) == "cannot create `metro abc`: interval must be a number, got `abc`");
    // a zero period is raised to 100 microseconds, not a stall of the scheduler
    const NodeId fast = hh.add("metro 0");
    const auto f = hh.probe(fast, 0);
    hh.bang(fast);
    hh.advance_ms(1);
    REQUIRE(f.len() == 11); // at 0, 0.1, ... 1.0 ms
}

TEST_CASE("metro: @autostart changes in place", "[nodes][time]")
{
    Harness hh = h();
    const NodeId m = hh.add("metro 10");
    REQUIRE(hh.engine.set_attr(m, "autostart", Value::from(true)).has_value());
    REQUIRE(hh.engine.set_attr(m, "autostart", Value::from(false)).has_value());
}

TEST_CASE("delay restarts and stops", "[nodes][time]")
{
    Harness hh = h();
    const NodeId d = hh.add("delay 100");
    const auto out = hh.probe(d, 0);
    hh.bang(d);
    hh.advance_ms(60);
    hh.bang(d); // restart at 60 -> fires at 160
    hh.advance_ms(200);
    REQUIRE(out.times_ms() == Times{160.0});
    out.take();
    hh.send(d, 0, I(30)); // a number sets the time and starts
    hh.send(d, 0, Value::symbol("stop"));
    hh.advance_ms(100);
    REQUIRE(out.values().empty());
    hh.send(d, 0, I(30));
    hh.advance_ms(40);
    REQUIRE(out.len() == 1);
    hh.send(d, 0, Value::symbol("oops"));
    REQUIRE(*hh.error(d) == "expected bang, stop or a delay time, got `oops`");
    REQUIRE(hh.engine.node_error(hh.add("del 5")) == nullptr); // the alias
}

TEST_CASE("arithmetic: hot and cold inlets, always Float", "[nodes][math]")
{
    Harness hh = h();
    const NodeId add = hh.add("+ 10");
    const auto out = hh.probe(add, 0);
    hh.send(add, 0, I(1));
    hh.send(add, 1, F(0.5));
    hh.send(add, 0, I(1));
    hh.send(add, 0, Value::list({I(2), I(3)}));
    hh.bang(add);
    REQUIRE(out.take() == std::vector<Value>{F(11.0), F(1.5), F(5.0), F(5.0)});

    const NodeId div = hh.add("/ 2");
    const auto o = hh.probe(div, 0);
    hh.send(div, 0, I(7));
    REQUIRE(o.take() == std::vector<Value>{F(3.5)});
    hh.send(div, 1, I(0));
    hh.send(div, 0, I(1));
    REQUIRE(o.take() == std::vector<Value>{F(INFINITY)});
    REQUIRE_FALSE(hh.error(div).has_value());

    const NodeId lt = hh.add("< 5");
    const auto l = hh.probe(lt, 0);
    hh.send(lt, 0, F(4.9));
    REQUIRE(l.take() == std::vector<Value>{Value::from(true)});
}

TEST_CASE("arithmetic: every operator", "[nodes][math]")
{
    struct Case
    {
        const char *op;
        double a, b;
        Value expect;
    };
    const Case cases[] = {
        {"+", 2, 3, F(5)},
        {"-", 2, 3, F(-1)},
        {"*", 2, 3, F(6)},
        {"/", 7, 2, F(3.5)},
        {"%", 7, 3, F(1)},
        {"%", -7, 3, F(-1)},
        {"pow", 2, 10, F(1024)},
        {"min", 2, 3, F(2)},
        {"max", 2, 3, F(3)},
        {"==", 2, 2, Value::from(true)},
        {"!=", 2, 2, Value::from(false)},
        {"<", 2, 3, Value::from(true)},
        {">", 2, 3, Value::from(false)},
        {"<=", 3, 3, Value::from(true)},
        {">=", 2, 3, Value::from(false)},
        {"&&", 1, 0, Value::from(false)},
        {"&&", 1, 2, Value::from(true)},
        {"||", 0, 0, Value::from(false)},
        {"||", 0, 2, Value::from(true)},
    };
    for (const Case &c : cases) {
        INFO(c.op << " " << c.a << " " << c.b);
        Harness hh = h();
        const NodeId n = hh.add(std::string(c.op));
        const auto out = hh.probe(n, 0);
        hh.send(n, 1, F(c.b));
        hh.send(n, 0, F(c.a));
        REQUIRE(out.take() == std::vector<Value>{c.expect});
    }
    // IEEE specials: the NaN rules of f64::min/max, 0/0 = NaN, fmod sign
    Harness hh = h();
    const NodeId mn = hh.add("min");
    const auto o = hh.probe(mn, 0);
    hh.send(mn, 1, F(std::nan("")));
    hh.send(mn, 0, F(1));
    REQUIRE(o.take() == std::vector<Value>{F(1)}); // min(1, NaN) = 1
    const NodeId dv = hh.add("/");
    const auto d = hh.probe(dv, 0);
    hh.send(dv, 0, F(0));
    REQUIRE(std::isnan(*d.take()[0].as_f64()));
}

TEST_CASE("arithmetic: errors", "[nodes][math]")
{
    Harness hh = h();
    const NodeId n = hh.add("*");
    const auto out = hh.probe(n, 0);
    hh.send(n, 0, Value::symbol("foo"));
    REQUIRE(*hh.error(n) == "left operand must be a number, got `foo`");
    hh.send(n, 1, Value::symbol("bar"));
    REQUIRE(*hh.error(n) == "inlet 1 `right` expects number, got symbol");
    hh.send(n, 0, Value::list({I(1), Value::symbol("x")}));
    REQUIRE(*hh.error(n) == "expected two numbers, got `1 x`");
    hh.send(n, 0, Value::list({I(1), I(2), I(3)}));
    REQUIRE(*hh.error(n) == "left operand must be a number, got `1 2 3`");
    REQUIRE(out.values().empty());
    hh.send(n, 0, I(2)); // a correct input clears the error
    REQUIRE_FALSE(hh.error(n).has_value());
    REQUIRE(*hh.error(hh.add("+ x")) == "cannot create `+ x`: operand must be a number, got `x`");
}

TEST_CASE("trigger sends right to left with conversions", "[nodes][flow]")
{
    Harness hh = h();
    const NodeId t = hh.add("t b i f 7");
    const auto p0 = hh.probe_labeled(t, 0, "b");
    hh.probe_labeled(t, 1, "i");
    hh.probe_labeled(t, 2, "f");
    hh.probe_labeled(t, 3, "const");
    hh.send(t, 0, F(2.7));
    const auto j = hh.journal();
    REQUIRE(j == std::vector<std::pair<std::string, Value>>{
                     {"const", I(7)}, {"f", F(2.7)}, {"i", I(2)}, {"b", Value::bang()}});
    REQUIRE(p0.values() == std::vector<Value>{Value::bang()});
}

TEST_CASE("trigger: s l a, lists and errors", "[nodes][flow]")
{
    Harness hh = h();
    const NodeId t = hh.add("t s l a");
    const auto a = hh.probe(t, 2);
    const auto l = hh.probe(t, 1);
    const auto s = hh.probe(t, 0);
    hh.send(t, 0, Value::list({I(1), I(2)}));
    REQUIRE(a.take() == std::vector<Value>{Value::list({I(1), I(2)})});
    REQUIRE(l.take() == std::vector<Value>{Value::list({I(1), I(2)})});
    REQUIRE(s.take() == std::vector<Value>{Value::symbol("1")}); // the first element as a symbol
    hh.send(t, 0, I(5));
    REQUIRE(l.take() == std::vector<Value>{Value::list({I(5)})});
    hh.bang(t);
    REQUIRE(l.take() == std::vector<Value>{Value::list({})});

    const NodeId f = hh.add("t f");
    const auto fo = hh.probe(f, 0);
    hh.send(f, 0, Value::symbol("x"));
    REQUIRE(*hh.error(f) == "cannot convert `x` to float");
    REQUIRE(fo.values().empty());
    const NodeId dflt = hh.add("t");
    REQUIRE(hh.engine.ports(dflt)->outlets.size() == 2); // default: b b
    REQUIRE(hh.engine.policy(dflt) == Policy::Any);
}

TEST_CASE("select: bangs the matching outlet, the rest goes to else", "[nodes][flow]")
{
    Harness hh = h();
    const NodeId s = hh.add("sel 1 stop");
    const auto one = hh.probe(s, 0);
    const auto stop = hh.probe(s, 1);
    const auto rest = hh.probe(s, 2);
    hh.send(s, 0, F(1.0)); // loosely equal to the int 1
    hh.send(s, 0, Value::symbol("stop"));
    hh.send(s, 0, I(2));
    REQUIRE(one.take() == std::vector<Value>{Value::bang()});
    REQUIRE(stop.take() == std::vector<Value>{Value::bang()});
    REQUIRE(rest.take() == std::vector<Value>{I(2)});
    REQUIRE(hh.engine.ports(s)->outlets[1].name == "stop");
    REQUIRE(hh.engine.ports(s)->outlets[2].name == "else");
    REQUIRE(*hh.error(hh.add("select")) == "cannot create `select`: at least one value expected");
}

TEST_CASE("counter wraps and resets", "[nodes][flow]")
{
    Harness hh = h();
    const NodeId c = hh.add("counter 1 3");
    const auto out = hh.probe(c, 0);
    const auto wrap = hh.probe(c, 1);
    for (int i = 0; i < 4; ++i)
        hh.bang(c);
    REQUIRE(out.take() == ints({1, 2, 3, 1}));
    REQUIRE(wrap.take().size() == 1);
    hh.send(c, 0, Value::symbol("reset"));
    hh.send(c, 1, I(3));
    hh.bang(c);
    REQUIRE(out.take() == ints({3}));
    hh.send(c, 0, I(5));
    REQUIRE(*hh.error(c) == "expected bang or reset, got `5`");
    hh.send(c, 1, Value::symbol("x"));
    REQUIRE(*hh.error(c) == "inlet 1 `set` expects number, got symbol");
    REQUIRE(*hh.error(hh.add("counter 5 2")) == "cannot create `counter 5 2`: max must be >= min");
    // without a max it counts on
    const NodeId u = hh.add("counter");
    const auto uo = hh.probe(u, 0);
    for (int i = 0; i < 3; ++i)
        hh.bang(u);
    REQUIRE(uo.take() == ints({0, 1, 2}));
}

TEST_CASE("float and int storage", "[nodes][store]")
{
    Harness hh = h();
    const NodeId f = hh.add("f 0.5");
    const auto out = hh.probe(f, 0);
    hh.bang(f);
    hh.send(f, 1, I(2));
    hh.bang(f);
    hh.send(f, 0, I(3));
    REQUIRE(out.take() == std::vector<Value>{F(0.5), F(2.0), F(3.0)});
    const NodeId i = hh.add("i");
    const auto o = hh.probe(i, 0);
    hh.send(i, 0, F(2.9));
    REQUIRE(o.take() == ints({2}));
    hh.send(i, 0, Value::symbol("x"));
    REQUIRE(*hh.error(i) == "expected a number, got `x`");
    REQUIRE(*hh.error(hh.add("int abc")) ==
            "cannot create `int abc`: initial value must be a number, got `abc`");
    // bool and int convert
    hh.send(f, 0, Value::from(true));
    REQUIRE(hh.engine.node_error(f) == nullptr);
}

TEST_CASE("a small patch counts metro ticks", "[nodes]")
{
    Harness hh = h();
    const NodeId m = hh.add("metro 100 @autostart");
    const NodeId c = hh.add("counter");
    const NodeId p = hh.add("print n");
    hh.connect(m, 0, c, 0);
    hh.connect(c, 0, p, 0);
    hh.advance_ms(300);
    // the tick at 0 was sent before the connections existed
    REQUIRE(hh.logs() == Lines{"n: 0", "n: 1", "n: 2"});
}

TEST_CASE("send and receive: a bus without a wire, delivered in id order", "[nodes][bus]")
{
    Harness hh = h();
    const NodeId r1 = hh.add("receive tone");
    const NodeId r2 = hh.add("r tone");
    const NodeId other = hh.add("r other");
    const NodeId s = hh.add("send tone");
    const auto p1 = hh.probe_labeled(r1, 0, "r1");
    const auto p2 = hh.probe_labeled(r2, 0, "r2");
    const auto po = hh.probe_labeled(other, 0, "other");
    hh.send(s, 0, I(7));
    REQUIRE(hh.journal() == std::vector<std::pair<std::string, Value>>{{"r1", I(7)}, {"r2", I(7)}});
    REQUIRE(po.values().empty());
    // the name on the right inlet of send
    hh.send(s, 1, Value::symbol("other"));
    hh.send(s, 0, I(8));
    REQUIRE(po.take() == std::vector<Value>{I(8)});
    // a receive that gets a new name moves buses
    hh.send(r1, 0, Value::symbol("other"));
    hh.send(s, 0, I(9));
    REQUIRE(po.take() == std::vector<Value>{I(9)});
    REQUIRE(p1.len() == 2);
    REQUIRE(p2.len() == 1);
    // send without a name
    const NodeId nameless = hh.add("send");
    hh.send(nameless, 0, I(1));
    REQUIRE(*hh.error(nameless) == "no bus name: give one as an argument or on the right inlet");
}

TEST_CASE("value: a shared variable", "[nodes][bus]")
{
    Harness hh = h();
    const NodeId a = hh.add("value x");
    const NodeId b = hh.add("v x");
    const NodeId other = hh.add("value y");
    const auto pa = hh.probe(a, 0);
    const auto pb = hh.probe(b, 0);
    const auto po = hh.probe(other, 0);
    hh.bang(a); // not set yet: 0
    REQUIRE(pa.take() == ints({0}));
    hh.send(a, 0, F(2.5)); // sets, no output
    REQUIRE(pa.values().empty());
    hh.bang(b);
    REQUIRE(pb.take() == std::vector<Value>{F(2.5)});
    hh.bang(other);
    REQUIRE(po.take() == ints({0}));
    REQUIRE(*hh.error(hh.add("value")) == "cannot create `value`: a variable name is expected");
}

TEST_CASE("inlet and outlet pass their input on; a subpatch uses them as ports",
          "[nodes][structure]")
{
    Harness hh = h();
    const NodeId in = hh.add("inlet");
    const auto out = hh.probe(in, 0);
    hh.send(in, 0, I(4));
    REQUIRE(out.take() == ints({4}));
    REQUIRE(hh.engine.policy(in) == Policy::Any);

    // p: a subpatch with `inlet -> + 1 -> outlet`
    auto g = std::make_shared<Graph>();
    NodeDef i("inlet");
    i.pos = {0, 0};
    NodeDef plus("+", {I(1)});
    plus.pos = {50, 0};
    NodeDef o("outlet");
    o.pos = {100, 0};
    const NodeId gi = g->add_node(i), gp = g->add_node(plus), go = g->add_node(o);
    REQUIRE(g->connect(PortRef{gi, 0}, PortRef{gp, 0}).has_value());
    REQUIRE(g->connect(PortRef{gp, 0}, PortRef{go, 0}).has_value());
    NodeDef sub("p");
    sub.sub = g;
    const NodeId p = hh.engine.add_node(sub);
    const auto po = hh.probe(p, 0);
    hh.send(p, 0, I(41));
    REQUIRE(po.take() == std::vector<Value>{F(42.0)});

    // clone without arguments cannot be created
    REQUIRE(hh.engine.node_error(hh.add("clone")) != nullptr);
}
