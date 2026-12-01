// Language-level nodes: named buses and variables, loops and branching (virtual clock). A port of
// rust:crates/hy-nodes-std/tests/language.rs (the parts about the nodes that exist: the generated
// reference comes with M3-08).
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using hy::testing::Harness;
using hy::testing::Probe;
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
Lines labels(const std::vector<std::pair<std::string, Value>> &j)
{
    Lines out;
    for (const auto &[l, v] : j)
        out.push_back(l);
    return out;
}

} // namespace

// --- send / receive ---------------------------------------------------------------------------

TEST_CASE("send reaches every receiver of the name and only them", "[language][bus]")
{
    Harness hh = h();
    const NodeId s = hh.add("send x");
    const NodeId r1 = hh.add("receive x"), r2 = hh.add("r x"), other = hh.add("receive y");
    const Probe p1 = hh.probe(r1, 0), p2 = hh.probe(r2, 0), po = hh.probe(other, 0);
    hh.send(s, 0, I(7));
    REQUIRE(p1.take() == ints({7}));
    REQUIRE(p2.take() == ints({7}));
    REQUIRE(po.take().empty());
}

TEST_CASE("the bus is served in the order of the sender's emits", "[language][bus]")
{
    Harness hh = h();
    // `t b b` sends right to left: the right outlet goes to the bus, the left to the probe
    const NodeId t = hh.add("t b b");
    const NodeId s = hh.add("s ping");
    const NodeId r = hh.add("r ping");
    hh.connect(t, 1, s, 0);
    hh.probe_labeled(t, 0, "left");
    hh.probe_labeled(r, 0, "bus");
    hh.send(t, 0, I(1));
    REQUIRE(labels(hh.journal()) == Lines{"bus", "left"}); // the right outlet (the bus) fires first
}

TEST_CASE("a receiver can be renamed and removed", "[language][bus]")
{
    Harness hh = h();
    const NodeId s = hh.add("send a");
    const NodeId r = hh.add("receive a");
    const Probe p = hh.probe(r, 0);
    hh.send(s, 0, I(1));
    REQUIRE(p.take() == ints({1}));
    // rename through the inlet: now it hears `b`
    hh.send(r, 0, Value::symbol("b"));
    hh.send(s, 0, I(2));
    REQUIRE(p.take().empty()); // no longer listens on a
    const NodeId sb = hh.add("send b");
    hh.send(sb, 0, I(3));
    REQUIRE(p.take() == ints({3}));
    // a removed node does not hear anything
    REQUIRE(hh.engine.remove_node(r).has_value());
    hh.send(sb, 0, I(4));
    REQUIRE(p.take().empty());
}

TEST_CASE("the name can come in on the right inlet and is required", "[language][bus]")
{
    Harness hh = h();
    const NodeId s = hh.add("send");
    hh.send(s, 0, I(1));
    REQUIRE(hh.error(s).value_or("").find("no bus name") != std::string::npos);
    const NodeId r = hh.add("receive z");
    const Probe p = hh.probe(r, 0);
    hh.send(s, 1, Value::symbol("z"));
    hh.send(s, 0, I(5));
    REQUIRE(p.take() == ints({5}));
}

TEST_CASE("a message loop through a bus is stopped by the cascade limit", "[language][bus]")
{
    Harness hh = h();
    const NodeId r = hh.add("receive loop");
    const NodeId s = hh.add("send loop");
    hh.connect(r, 0, s, 0);
    hh.send(s, 0, I(1));
    REQUIRE(hh.engine.metrics().aborted_cascades >= 1);
}

// --- value ------------------------------------------------------------------------------------

TEST_CASE("value nodes of the same name share one variable", "[language][bus]")
{
    Harness hh = h();
    const NodeId a = hh.add("value gain"), b = hh.add("v gain");
    const Probe out = hh.probe(b, 0);
    hh.bang(b);
    REQUIRE(out.take() == ints({0})); // unset reads as 0
    hh.send(a, 0, F(2.5));
    REQUIRE(out.take().empty()); // setting is silent
    hh.bang(b);
    REQUIRE(out.take() == std::vector<Value>{F(2.5)});
    // another name is another variable
    const NodeId c = hh.add("value other");
    const Probe oc = hh.probe(c, 0);
    hh.bang(c);
    REQUIRE(oc.take() == ints({0}));
}

TEST_CASE("variables are cleared when a patch is loaded", "[language][bus]")
{
    Harness hh = h();
    const NodeId a = hh.add("value v");
    hh.send(a, 0, I(9));
    hh.engine.load(Patch{});
    const NodeId b = hh.add("value v");
    const Probe out = hh.probe(b, 0);
    hh.bang(b);
    REQUIRE(out.take() == ints({0}));
}

// --- loops and branching ----------------------------------------------------------------------

TEST_CASE("iter sends each element with its index, then done", "[language][control]")
{
    Harness hh = h();
    const NodeId it = hh.add("iter");
    hh.probe_labeled(it, 0, "item");
    hh.probe_labeled(it, 1, "index");
    hh.probe_labeled(it, 2, "done");
    hh.send(it, 0, Value::list({Value::symbol("a"), I(2)}));
    Lines j;
    for (const auto &[l, v] : hh.journal())
        j.push_back(l + "=" + to_string(v));
    REQUIRE(j == Lines{"index=0", "item=a", "index=1", "item=2", "done=bang"});
    // a scalar is one element; an empty list only finishes
    hh.send(it, 0, I(5));
    REQUIRE(hh.journal().size() == 3);
    hh.send(it, 0, Value::list({}));
    const auto done = hh.journal();
    REQUIRE(done.size() == 1);
    REQUIRE(done[0].first == "done");
    // an array goes by its elements as Float; a bang is nothing
    hh.send(it, 0, Value::array(Array::i64({3, 4})));
    REQUIRE(hh.journal().size() == 5);
    hh.bang(it);
    REQUIRE(hh.journal().size() == 1);
}

TEST_CASE("for counts up, down, with steps and floats", "[language][control]")
{
    Harness hh = h();
    const NodeId f = hh.add("for 1 5");
    const Probe out = hh.probe(f, 0);
    const Probe done = hh.probe(f, 1);
    hh.bang(f);
    REQUIRE(out.take() == ints({1, 2, 3, 4, 5}));
    REQUIRE(done.take() == std::vector<Value>{Value::bang()});
    // the range and step are cold inlets
    hh.send(f, 1, I(10));
    hh.send(f, 2, I(0));
    hh.send(f, 3, I(-5));
    hh.bang(f);
    REQUIRE(out.take() == ints({10, 5, 0}));
    // a step that never reaches the end yields nothing, but still finishes
    hh.send(f, 3, I(5));
    hh.bang(f);
    REQUIRE(out.take().empty());
    REQUIRE(done.take().size() == 2);
    // floats do not drift
    const NodeId g = hh.add("for 0 1 0.25");
    const Probe go = hh.probe(g, 0);
    hh.bang(g);
    REQUIRE(go.take() == std::vector<Value>{F(0.0), F(0.25), F(0.5), F(0.75), F(1.0)});
    // step 0 is an error, not a hang
    hh.send(g, 3, I(0));
    hh.bang(g);
    REQUIRE(hh.error(g).value_or("").find("step") != std::string::npos);
    REQUIRE(*hh.error(g) == "step must not be 0");
}

TEST_CASE("for has a step limit", "[language][control]")
{
    Harness hh = h();
    const NodeId f = hh.add("for 0 100000000");
    const Probe out = hh.probe(f, 0);
    hh.bang(f);
    REQUIRE(hh.error(f).value_or("").find("iterations") != std::string::npos);
    REQUIRE(*hh.error(f) == "more than 1000000 iterations: check start, end, step");
    REQUIRE(out.len() <= 1'000'000);
}

TEST_CASE("for: mixed types give floats; bad arguments", "[language][control]")
{
    Harness hh = h();
    const NodeId f = hh.add("for 0 2 1.0");
    const Probe out = hh.probe(f, 0);
    hh.bang(f);
    REQUIRE(out.take() == std::vector<Value>{F(0.0), F(1.0), F(2.0)});
    const NodeId bad = hh.add("for a");
    hh.bang(bad);
    REQUIRE(*hh.error(bad) == "start, end and step must be numbers");
}

TEST_CASE("uzi sends N bangs with a one-based index", "[language][control]")
{
    Harness hh = h();
    const NodeId u = hh.add("uzi 3");
    hh.probe_labeled(u, 0, "bang");
    hh.probe_labeled(u, 1, "done");
    hh.probe_labeled(u, 2, "index");
    hh.bang(u);
    REQUIRE(labels(hh.journal()) ==
            Lines{"index", "bang", "index", "bang", "index", "bang", "done"});
    // a number on the left inlet sets N and runs
    hh.send(u, 0, I(2));
    REQUIRE(hh.journal().size() == 5);
    // the right inlet sets without running
    hh.send(u, 1, I(0));
    hh.bang(u);
    REQUIRE(hh.journal().size() == 1);
    // the limit
    hh.send(u, 0, I(2'000'000));
    REQUIRE(*hh.error(u) == "more than 1000000 iterations");
    REQUIRE(hh.journal().empty());
}

TEST_CASE("while repeats the body until the condition is false", "[language][control]")
{
    Harness hh = h();
    // body bang -> counter -> `< 3` -> back into the loop
    const NodeId w = hh.add("while");
    const NodeId c = hh.add("counter 0");
    const NodeId lt = hh.add("< 3");
    hh.connect(w, 0, c, 0);
    // the probe is first in the fan-out: depth first, the rest of the loop runs inside `< 3`
    const Probe counted = hh.probe(c, 0);
    hh.connect(c, 0, lt, 0);
    hh.connect(lt, 0, w, 1);
    const Probe done = hh.probe(w, 1);
    hh.bang(w);
    REQUIRE(counted.take() == ints({0, 1, 2, 3}));
    REQUIRE(done.take() == std::vector<Value>{Value::bang()});
    // the loop can run again
    hh.bang(w);
    REQUIRE(done.take() == std::vector<Value>{Value::bang()});
}

TEST_CASE("while stops at its iteration limit", "[language][control]")
{
    Harness hh = h();
    const NodeId w = hh.add("while 5");
    const NodeId always = hh.add("float 1");
    hh.connect(w, 0, always, 0);
    hh.connect(always, 0, w, 1);
    const Probe body = hh.probe(w, 0);
    const Probe done = hh.probe(w, 1);
    hh.bang(w);
    REQUIRE(body.take().size() == 5);
    REQUIRE(done.take() == std::vector<Value>{Value::bang()});
    REQUIRE(*hh.error(w) == "loop stopped after 5 iterations (limit)");
    // a condition that arrives without a running loop is ignored
    hh.send(w, 1, I(1));
    REQUIRE(body.take().empty());
}

TEST_CASE("case sends to the first matching pattern, or else", "[language][control]")
{
    Harness hh = h();
    const NodeId c = hh.add("case 0 <10 10..20 on *");
    std::vector<Probe> outs;
    for (int i = 0; i < 6; ++i)
        outs.push_back(hh.probe(c, i));
    const auto hits = [&outs] {
        std::vector<std::size_t> v;
        for (std::size_t i = 0; i < outs.size(); ++i)
            if (!outs[i].take().empty())
                v.push_back(i);
        return v;
    };
    struct Case
    {
        Value input;
        std::size_t outlet;
    };
    for (const Case &k :
         {Case{I(0), 0}, Case{I(5), 1}, Case{I(15), 2}, Case{Value::symbol("on"), 3},
          Case{Value::symbol("zzz"), 4}, Case{I(50), 4}}) {
        INFO(to_string(k.input));
        hh.send(c, 0, k.input);
        REQUIRE(hits() == std::vector<std::size_t>{k.outlet});
    }
    // without a catch-all the last outlet is `else`
    const NodeId d = hh.add("case 1 2");
    const Probe else_out = hh.probe(d, 2);
    hh.send(d, 0, I(3));
    REQUIRE(else_out.take() == ints({3}));
    REQUIRE(hh.engine.ports(c)->outlets[2].name == "10..20");
    REQUIRE(hh.engine.ports(c)->outlets[5].name == "else");
    REQUIRE(*hh.error(hh.add("case")) == "cannot create `case`: at least one pattern expected");
}

TEST_CASE("case patterns", "[language][control]")
{
    Harness hh = h();
    // outlets: 0 `>=2.5`, 1 `!=3`, 2 `5..1` (= 1..5), 3 `<=-1`, 4 `a<b` (a plain symbol), 5 else
    const NodeId c = hh.add("case >=2.5 !=3 5..1 <=-1 a<b");
    std::vector<Probe> outs;
    for (int i = 0; i < 6; ++i)
        outs.push_back(hh.probe(c, i));
    const auto first_hit = [&](const Value &v) {
        hh.send(c, 0, v);
        std::size_t hit = 99;
        for (std::size_t i = 0; i < outs.size(); ++i)
            if (!outs[i].take().empty() && hit == 99)
                hit = i;
        return hit;
    };
    REQUIRE(first_hit(F(2.5)) == 0);
    REQUIRE(first_hit(F(3.0)) == 0);               // 3 >= 2.5: the first match wins
    REQUIRE(first_hit(I(1)) == 1);                 // 1 != 3
    REQUIRE(first_hit(I(-7)) == 1);                // also != 3, before `<=-1`
    REQUIRE(first_hit(Value::symbol("a<b")) == 1); // != 3 holds for a symbol too
    // a non-number never matches a comparison
    REQUIRE(hh.engine.ports(c)->outlets[4].name == "a<b");
    REQUIRE(hh.engine.ports(c)->outlets[2].name == "5..1");
}

TEST_CASE("case @all sends to every match", "[language][control]")
{
    Harness hh = h();
    const NodeId c = hh.add("case <10 <5 @all 1");
    const Probe a = hh.probe(c, 0), b = hh.probe(c, 1), e = hh.probe(c, 2);
    hh.send(c, 0, I(3));
    REQUIRE(std::tuple(a.take().size(), b.take().size(), e.take().size()) ==
            std::tuple(1u, 1u, 0u));
    hh.send(c, 0, I(7));
    REQUIRE(std::tuple(a.take().size(), b.take().size(), e.take().size()) ==
            std::tuple(1u, 0u, 0u));
    hh.send(c, 0, I(70));
    REQUIRE(std::tuple(a.take().size(), b.take().size(), e.take().size()) ==
            std::tuple(0u, 0u, 1u));
}

TEST_CASE("switch is gate", "[language][control]")
{
    Harness hh = h();
    const NodeId s = hh.add("switch 2");
    const Probe o1 = hh.probe(s, 0), o2 = hh.probe(s, 1);
    hh.send(s, 0, I(2));
    hh.send(s, 1, Value::symbol("x"));
    REQUIRE(o1.take().empty());
    REQUIRE(o2.take() == std::vector<Value>{Value::symbol("x")});
}
