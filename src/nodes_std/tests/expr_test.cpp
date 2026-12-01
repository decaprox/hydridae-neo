// Port of expr_* and formula_* of rust:crates/hy-nodes-std/tests/math.rs.
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "signal.hpp"

using namespace hy;
using namespace hy::nodes_std;
using hy::testing::Harness;

namespace {

Harness h()
{
    return Harness(make_registry());
}
Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}
Value arr(std::vector<double> v)
{
    return Value::array(Array::f64(std::move(v)));
}
Value wave(std::vector<double> v, double dt)
{
    return Value::waveform(Waveform{Timestamp{1000}, dt, std::nullopt, Array::f64(std::move(v))});
}
std::vector<double> floats(const Value &v)
{
    const auto s = samples(v);
    REQUIRE(s.has_value());
    return s->first;
}
std::vector<std::string> names(const std::vector<PortSpec> &ports)
{
    std::vector<std::string> out;
    for (const auto &p : ports)
        out.push_back(p.name);
    return out;
}

} // namespace

TEST_CASE("expr: scalars, lists and errors", "[expr]")
{
    Harness hh = h();
    const NodeId e = hh.add("expr a * x + b");
    REQUIRE(names(hh.engine.ports(e)->inlets) == std::vector<std::string>{"a", "x", "b"});
    auto out = hh.probe(e, 0);
    hh.send(e, 1, I(3)); // cold
    hh.send(e, 2, I(1));
    hh.send(e, 0, I(2));
    hh.send(e, 0, Value::list({I(1), I(10), I(5)})); // list fills inlets
    hh.bang(e);
    REQUIRE(out.take() == std::vector<Value>{F(7.0), F(15.0), F(15.0)});

    const NodeId m = hh.add("expr $f1 > 0 ? sqrt($f1) : -1");
    auto o = hh.probe(m, 0);
    hh.send(m, 0, I(16));
    hh.send(m, 0, I(-4));
    REQUIRE(o.take() == std::vector<Value>{F(4.0), F(-1.0)});

    const NodeId bad = hh.add("expr 1 +");
    REQUIRE(hh.error(bad).value().contains("cannot create"));
    const NodeId order = hh.add("expr a - b @in b a");
    auto oo = hh.probe(order, 0);
    hh.send(order, 1, I(10)); // a
    hh.send(order, 0, I(3));  // b, hot
    REQUIRE(oo.take() == std::vector<Value>{F(7.0)});
}

TEST_CASE("expr: arrays and waveforms", "[expr]")
{
    Harness hh = h();
    const NodeId e = hh.add("expr x * k + 1");
    auto out = hh.probe(e, 0);
    hh.send(e, 1, I(2));
    hh.send(e, 0, arr({1, 2, 3}));
    REQUIRE(floats(out.take()[0]) == std::vector<double>{3, 5, 7});
    hh.send(e, 0, arr({}));
    REQUIRE(floats(out.take()[0]).empty()); // empty array in, empty array out
    hh.send(e, 1, arr({1, 1}));
    hh.send(e, 0, arr({1, 2, 3}));
    REQUIRE(hh.error(e).value().contains("lengths differ"));
    hh.send(e, 1, I(10));
    hh.send(e, 0, wave({1, 2}, 0.5));
    const auto v = out.take();
    REQUIRE(v.size() == 1);
    const auto *w = v[0].get_if<WaveformPtr>();
    REQUIRE(w != nullptr);
    REQUIRE((*w)->dt == 0.5);
    REQUIRE((*w)->t0 == Timestamp{1000});
    REQUIRE(floats(v[0]) == std::vector<double>{11, 21});
}

TEST_CASE("formula: several outputs", "[expr]")
{
    Harness hh = h();
    NodeDef def("formula");
    def.attrs.emplace("code", Value::list({Value::string("p = v * i"), Value::string("_r = v / i"),
                                           Value::string("r = min(_r, 1000)")}));
    const NodeId f = hh.engine.add_node(def);
    const Ports ports = *hh.engine.ports(f);
    REQUIRE(names(ports.inlets) == std::vector<std::string>{"v", "i"});
    REQUIRE(names(ports.outlets) == std::vector<std::string>{"p", "r"});
    hh.probe_labeled(f, 0, "p");
    hh.probe_labeled(f, 1, "r");
    hh.send(f, 1, F(2.0));
    hh.send(f, 0, F(10.0));
    const auto j = hh.journal();
    REQUIRE(j.size() == 2);
    REQUIRE(j[0] == std::pair<std::string, Value>{"r", F(5.0)}); // right to left
    REQUIRE(j[1] == std::pair<std::string, Value>{"p", F(20.0)});

    const NodeId g = hh.add("formula y = x * 2; z = y + 1");
    REQUIRE(hh.engine.ports(g)->outlets.size() == 2);
}
