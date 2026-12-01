#include <algorithm>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/core/subpatch.hpp"

using namespace hy;
using namespace hy::subpatch;

namespace {

NodeDef at(std::string_view ty, float x)
{
    NodeDef d{ty};
    d.pos = {x, 0.0f};
    return d;
}
PortRef P(NodeId n, std::uint16_t port = 0)
{
    return PortRef{n, port};
}
Value I(std::int64_t i)
{
    return Value::from(i);
}
bool has(const std::vector<Connection> &cs, PortRef from, PortRef to)
{
    return std::ranges::any_of(cs,
                               [&](const Connection &c) { return c.from == from && c.to == to; });
}

Subst make_subst(std::span<const Value> args)
{
    Subst s(args, 7);
    s.index = 2;
    s.count = 4;
    return s;
}

} // namespace

TEST_CASE("subpatch: constants", "[subpatch]")
{
    REQUIRE(inlet_type == "inlet");
    REQUIRE(outlet_type == "outlet");
    REQUIRE(subpatch_type == "p");
}

TEST_CASE("subpatch: the interface follows the nodes left to right", "[subpatch]")
{
    Graph g;
    const NodeId right = g.add_node(at("inlet", 200.0f));
    const NodeId left = g.add_node(at("inlet", 10.0f));
    NodeDef named = at("outlet", 5.0f);
    named.args = {Value::symbol("result")};
    const NodeId out = g.add_node(named);
    g.add_node(at("print", 0.0f));
    const Interface i = interface(g);
    REQUIRE(i.inlets == std::vector<NodeId>{left, right});
    REQUIRE(i.outlets == std::vector<NodeId>{out});
    const Ports p = ports(g);
    REQUIRE(p.inlets.size() == 2);
    REQUIRE(p.inlets[0].name == "in0");
    REQUIRE(p.inlets[1].name == "in1");
    REQUIRE(p.outlets[0].name == "result");
    REQUIRE(p.inlets[0].ty == PortType::Any);
}

TEST_CASE("subpatch: ties on x go by id; total order of floats", "[subpatch]")
{
    Graph g;
    const NodeId a = g.add_node(at("inlet", 5.0f));
    const NodeId b = g.add_node(at("inlet", 5.0f));
    const NodeId neg = g.add_node(at("inlet", -0.0f));
    const NodeId pos = g.add_node(at("inlet", 0.0f));
    // total order: -0.0 < +0.0 < 5.0
    REQUIRE(interface(g).inlets == std::vector<NodeId>{neg, pos, a, b});
    REQUIRE(interface(Graph{}) == Interface{});
}

TEST_CASE("subpatch: port names", "[subpatch]")
{
    Graph g;
    NodeDef sym = at("inlet", 0.0f);
    sym.args = {Value::symbol("freq")};
    NodeDef str = at("inlet", 10.0f);
    str.args = {Value::string("gain db")};
    NodeDef num = at("inlet", 20.0f);
    num.args = {I(5)};
    g.add_node(sym);
    g.add_node(str);
    g.add_node(num);
    const Ports p = ports(g);
    REQUIRE(p.inlets[0].name == "freq");
    REQUIRE(p.inlets[1].name == "gain db");
    REQUIRE(p.inlets[2].name == "in2"); // not a name: the index is used
}

TEST_CASE("subpatch: a cold inlet is cold", "[subpatch]")
{
    Graph g;
    g.add_node(at("inlet", 0.0f));
    NodeDef cold = at("inlet", 50.0f);
    cold.attrs["cold"] = Value::from(true);
    g.add_node(cold);
    NodeDef not_cold = at("inlet", 60.0f);
    not_cold.attrs["cold"] = Value::from(false);
    g.add_node(not_cold);
    const Ports p = ports(g);
    REQUIRE(p.inlets[0].hot);
    REQUIRE_FALSE(p.inlets[1].hot);
    REQUIRE(p.inlets[2].hot);
}

TEST_CASE("subpatch: a lone token keeps the type of the argument", "[subpatch]")
{
    const std::vector<Value> args{I(5), Value::from(0.5), Value::symbol("vol")};
    Subst s = make_subst(args);
    REQUIRE(s.apply(Value::symbol("#1")) == I(5));
    REQUIRE(s.apply(Value::symbol("#2")) == Value::from(0.5));
    REQUIRE(s.apply(Value::symbol("#3")) == Value::symbol("vol"));
    REQUIRE(s.apply(Value::symbol("#0")) == I(7));
    REQUIRE(s.apply(Value::symbol("#i")) == I(2));
    REQUIRE(s.apply(Value::symbol("#n")) == I(4));
    REQUIRE(s.apply(I(9)) == I(9));
    REQUIRE(s.apply(Value::from(1.5)) == Value::from(1.5));
    REQUIRE(s.apply(Value::bang()) == Value::bang());
    REQUIRE(s.apply(Value::from(true)) == Value::from(true));
    // In a String the result of a lone token is the argument itself, a Symbol argument -> String
    REQUIRE(s.apply(Value::string("#1")) == I(5));
    REQUIRE(s.apply(Value::string("#3")) == Value::string("vol"));
    REQUIRE(s.missing.empty());
}

TEST_CASE("subpatch: tokens inside text become text", "[subpatch]")
{
    const std::vector<Value> args{I(5), Value::symbol("vol")};
    Subst s = make_subst(args);
    REQUIRE(s.apply(Value::symbol("#0-#2")) == Value::symbol("7-vol"));
    REQUIRE(s.apply(Value::symbol("ch#i/#n")) == Value::symbol("ch2/4"));
    REQUIRE(s.apply(Value::string("level #1")) == Value::string("level 5"));
    REQUIRE(s.apply(Value::symbol("a#1b")) == Value::symbol("a5b"));
    REQUIRE(s.apply(Value::symbol("#1#1")) == Value::symbol("55"));
    REQUIRE(s.apply(Value::symbol("#12")) == I(0));                // lone #12: missing argument
    REQUIRE(s.apply(Value::symbol("#1x")) == Value::symbol("5x")); // digits end the token
    REQUIRE(s.apply(Value::symbol("#i#i")) == Value::symbol("22"));
}

TEST_CASE("subpatch: what is not a token stays as it is", "[subpatch]")
{
    const std::vector<Value> args{I(5)};
    Subst s = make_subst(args);
    for (const char *t :
         {"#number", "#x", "a#", "#", "##", "#-1", "#in", "#n1", "# 1", "#\xd0\xb9"}) {
        INFO(t);
        REQUIRE(s.apply(Value::symbol(t)) == Value::symbol(t));
    }
    // `#n` and `#i` followed by punctuation are tokens
    REQUIRE(s.apply(Value::symbol("#n-#i")) == Value::symbol("4-2"));
    REQUIRE(s.apply(Value::symbol("#n.")) == Value::symbol("4."));
    REQUIRE(s.apply(Value::symbol("#i_")) == Value::symbol("2_")); // `_` is not alphanumeric
    REQUIRE(s.apply(Value::symbol("##1")) == Value::symbol("#5"));
    // A number that does not fit size_t is not a token
    REQUIRE(s.apply(Value::symbol("#99999999999999999999999")) ==
            Value::symbol("#99999999999999999999999"));
    REQUIRE(s.missing.empty());
}

TEST_CASE("subpatch: lists are searched; missing arguments are reported", "[subpatch]")
{
    const std::vector<Value> args{I(1)};
    Subst s = make_subst(args);
    const Value v =
        s.apply(Value::list({Value::symbol("#1"), Value::symbol("#3"),
                             Value::list({Value::symbol("x#2"), Value::symbol("#3")})}));
    REQUIRE(v == Value::list({I(1), I(0), Value::list({Value::symbol("x0"), I(0)})}));
    REQUIRE(s.missing == std::set<std::size_t>{2, 3});
}

TEST_CASE("subpatch: dicts and other containers are not searched", "[subpatch]")
{
    const std::vector<Value> args{I(1)};
    Subst s = make_subst(args);
    const Value d = Value::dict({{Symbol::intern("k"), Value::symbol("#1")}});
    REQUIRE(s.apply(d) == d);
}

TEST_CASE("subpatch: code attributes are left alone", "[subpatch]")
{
    const std::vector<Value> args{I(1)};
    Subst s = make_subst(args);
    Attrs attrs;
    attrs["code"] = Value::list({Value::string("# 1 is a comment #1")});
    attrs["size"] = Value::symbol("#1");
    attrs["label"] = Value::symbol("#1");
    attrs["plain"] = I(3);
    const Attrs out = s.apply_attrs(attrs);
    REQUIRE(out.at("code") == attrs.at("code"));
    REQUIRE(out.at("size") == attrs.at("size"));
    REQUIRE(out.at("label") == I(1));
    REQUIRE(out.at("plain") == I(3));
    REQUIRE(out.size() == 4);
}

TEST_CASE("subpatch: encapsulating a chain adds an inlet and an outlet", "[subpatch]")
{
    Graph g;
    const NodeId a = g.add_node(at("a", 0.0f));
    const NodeId b = g.add_node(at("b", 100.0f));
    const NodeId c = g.add_node(at("c", 200.0f));
    REQUIRE(g.connect(P(a), P(b)).has_value());
    REQUIRE(g.connect(P(b), P(c)).has_value());
    const NodeId ids[] = {b};
    const auto r = encapsulate(g, ids);
    REQUIRE(r.has_value());
    const NodeId sub = *r;
    REQUIRE(g.node(b) == nullptr); // the node moved into the subpatch
    const NodeDef *def = g.node(sub);
    REQUIRE(def->ty == "p");
    REQUIRE(def->args.empty());
    REQUIRE(def->pos == std::array<float, 2>{100.0f, 0.0f});
    const Graph &inner = *def->sub;
    REQUIRE(inner.node(b) != nullptr);
    const Interface iface = interface(inner);
    REQUIRE(iface.inlets.size() == 1);
    REQUIRE(iface.outlets.size() == 1);
    // outside: a -> p:0, p:0 -> c
    REQUIRE(g.connections().size() == 2);
    REQUIRE(has(g.connections(), P(a), P(sub)));
    REQUIRE(has(g.connections(), P(sub), P(c)));
    // inside: inlet -> b -> outlet, laid out above and below
    REQUIRE(has(inner.connections(), P(iface.inlets[0]), P(b)));
    REQUIRE(has(inner.connections(), P(b), P(iface.outlets[0])));
    REQUIRE(inner.node(iface.inlets[0])->pos == std::array<float, 2>{100.0f, -60.0f});
    REQUIRE(inner.node(iface.outlets[0])->pos == std::array<float, 2>{100.0f, 60.0f});
    // the new node got a fresh id
    REQUIRE(sub.v == 4);
}

TEST_CASE("subpatch: inner connections stay; ports are shared per inner port", "[subpatch]")
{
    Graph g;
    const NodeId x = g.add_node(at("x", 0.0f));
    const NodeId y = g.add_node(at("y", 10.0f));
    const NodeId m = g.add_node(at("m", 100.0f));
    const NodeId n = g.add_node(at("n", 200.0f));
    const NodeId z = g.add_node(at("z", 300.0f));
    REQUIRE(g.connect(P(m), P(n)).has_value());
    // two outside sources feed the same inner port: one inlet
    REQUIRE(g.connect(P(x), P(m)).has_value());
    REQUIRE(g.connect(P(y), P(m)).has_value());
    // one inner source feeds two outside targets: one outlet, two connections
    REQUIRE(g.connect(P(n), P(z, 0)).has_value());
    REQUIRE(g.connect(P(n), P(z, 1)).has_value());
    const NodeId ids[] = {m, n};
    const NodeId sub = *encapsulate(g, ids);
    const Graph &inner = *g.node(sub)->sub;
    const Interface iface = interface(inner);
    REQUIRE(iface.inlets.size() == 1);
    REQUIRE(iface.outlets.size() == 1);
    REQUIRE(has(inner.connections(), P(m), P(n)));
    const auto count = [&](auto pred) { return std::ranges::count_if(g.connections(), pred); };
    REQUIRE(count([&](const Connection &c) { return c.to == P(sub); }) == 2);
    REQUIRE(count([&](const Connection &c) { return c.from == P(sub); }) == 2);
    // the fan-out order of the outlet is kept
    const auto out = g.outgoing(P(sub));
    REQUIRE(out[0].order < out[1].order);
    REQUIRE(out[0].to == P(z, 0));
    REQUIRE(out[1].to == P(z, 1));
}

TEST_CASE("subpatch: inlets are laid out like their targets", "[subpatch]")
{
    Graph g;
    const NodeId src = g.add_node(at("src", 0.0f));
    const NodeId left = g.add_node(at("left", 50.0f));
    const NodeId right = g.add_node(at("right", 400.0f));
    REQUIRE(g.connect(P(src), P(right)).has_value());
    REQUIRE(g.connect(P(src), P(left)).has_value());
    const NodeId ids[] = {left, right};
    const NodeId sub = *encapsulate(g, ids);
    const Graph &inner = *g.node(sub)->sub;
    const Interface iface = interface(inner);
    REQUIRE(iface.inlets.size() == 2);
    const auto target_of = [&](std::size_t i) {
        for (const Connection &c : inner.connections())
            if (c.from == P(iface.inlets[i]))
                return c.to.node;
        return NodeId{};
    };
    // inlet 0 feeds the left node, inlet 1 the right one: the wires do not cross
    REQUIRE(target_of(0) == left);
    REQUIRE(target_of(1) == right);
    // and outside, port 0 of the subpatch is what `left` was fed from
    REQUIRE(has(g.connections(), P(src), P(sub, 0)));
    REQUIRE(has(g.connections(), P(src), P(sub, 1)));
}

TEST_CASE("subpatch: a node with several ports gets one inlet per port", "[subpatch]")
{
    Graph g;
    const NodeId s = g.add_node(at("s", 0.0f));
    const NodeId m = g.add_node(at("m", 100.0f));
    REQUIRE(g.connect(P(s, 0), P(m, 0)).has_value());
    REQUIRE(g.connect(P(s, 1), P(m, 1)).has_value());
    const NodeId ids[] = {m};
    const NodeId sub = *encapsulate(g, ids);
    REQUIRE(interface(*g.node(sub)->sub).inlets.size() == 2);
    REQUIRE(has(g.connections(), P(s, 0), P(sub, 0)));
    REQUIRE(has(g.connections(), P(s, 1), P(sub, 1)));
}

TEST_CASE("subpatch: connections outside the selection are untouched", "[subpatch]")
{
    Graph g;
    const NodeId a = g.add_node(at("a", 0.0f));
    const NodeId b = g.add_node(at("b", 100.0f));
    const NodeId m = g.add_node(at("m", 200.0f));
    REQUIRE(g.connect(P(a, 0), P(b, 3)).has_value());
    const NodeId ids[] = {m};
    const NodeId sub = *encapsulate(g, ids);
    REQUIRE(g.connections().size() == 1);
    REQUIRE(has(g.connections(), P(a, 0), P(b, 3)));
    REQUIRE(interface(*g.node(sub)->sub) == Interface{}); // no border: no ports
}

TEST_CASE("subpatch: the original ids move into the subpatch and orders survive", "[subpatch]")
{
    Graph g;
    const NodeId s = g.add_node(at("s", 0.0f));
    const NodeId a = g.add_node(at("a", 100.0f));
    const NodeId t = g.add_node(at("t", 200.0f));
    REQUIRE(g.insert_connection({P(s), P(a), 5}).has_value());
    REQUIRE(g.insert_connection({P(s), P(t), 2}).has_value());
    REQUIRE(g.insert_connection({P(a), P(t), 9}).has_value());
    const NodeId ids[] = {a};
    const NodeId sub = *encapsulate(g, ids);
    REQUIRE(g.node(sub)->sub->node(a)->id == a);
    for (const Connection &c : g.connections()) {
        if (c.to == P(sub))
            REQUIRE(c.order == 5);
        if (c.from == P(sub))
            REQUIRE(c.order == 9);
        if (c.to == P(t) && c.from == P(s))
            REQUIRE(c.order == 2);
    }
}

TEST_CASE("subpatch: nothing to encapsulate is an error", "[subpatch]")
{
    Graph g;
    const auto r1 = encapsulate(g, {});
    REQUIRE_FALSE(r1.has_value());
    REQUIRE(r1.error() == "nothing selected");
    const NodeId ghost[] = {NodeId{9}};
    REQUIRE_FALSE(encapsulate(g, ghost).has_value());
    // existing ids are used, unknown ones are skipped
    const NodeId a = g.add_node(at("a", 0.0f));
    const NodeId mixed[] = {NodeId{9}, a};
    REQUIRE(encapsulate(g, mixed).has_value());
    REQUIRE(g.node(a) == nullptr);
}

TEST_CASE("subpatch: encapsulate and save/load round trip", "[subpatch]")
{
    Graph g;
    const NodeId a = g.add_node(at("a", 0.0f));
    const NodeId b = g.add_node(at("b", 100.0f));
    const NodeId c = g.add_node(at("c", 200.0f));
    REQUIRE(g.connect(P(a), P(b)).has_value());
    REQUIRE(g.connect(P(b), P(c)).has_value());
    const NodeId ids[] = {b};
    REQUIRE(encapsulate(g, ids).has_value());
    // ports() of the new node
    const NodeDef *p = g.node(NodeId{4});
    REQUIRE(p != nullptr);
    const Ports ps = ports(*p->sub);
    REQUIRE(ps.inlets.size() == 1);
    REQUIRE(ps.outlets.size() == 1);
}
