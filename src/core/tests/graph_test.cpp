#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/core/graph.hpp"

using namespace hy;

namespace {
PortRef P(NodeId n, std::uint16_t port = 0)
{
    return PortRef{n, port};
}
std::vector<NodeId> targets(const Graph &g, PortRef from)
{
    std::vector<NodeId> v;
    for (const Connection &c : g.outgoing(from))
        v.push_back(c.to.node);
    return v;
}
} // namespace

TEST_CASE("graph: ids start at 1 and are not reused", "[graph]")
{
    Graph g;
    const NodeId a = g.add_node(NodeDef("a"));
    REQUIRE(a.v == 1);
    REQUIRE(g.node(a)->id == a);
    REQUIRE(g.remove_node(a).has_value());
    const NodeId b = g.add_node(NodeDef("b"));
    REQUIRE(b != a);
    REQUIRE(b.v == 2);
    REQUIRE(g.size() == 1);
    REQUIRE(g.node(a) == nullptr);
}

TEST_CASE("graph: insert_node keeps the id and moves next_id", "[graph]")
{
    Graph g;
    NodeDef d("x");
    d.id = NodeId{7};
    REQUIRE(g.insert_node(d).has_value());
    const auto dup = g.insert_node(d);
    REQUIRE_FALSE(dup.has_value());
    REQUIRE(dup.error().kind == GraphError::Kind::DuplicateNode);
    REQUIRE(dup.error().message() == "node #7 already exists");
    REQUIRE(g.add_node(NodeDef("y")).v == 8);
    // A smaller id does not pull next_id back
    NodeDef e("z");
    e.id = NodeId{3};
    REQUIRE(g.insert_node(e).has_value());
    REQUIRE(g.add_node(NodeDef("w")).v == 9);
    // Nodes are ordered by id
    std::vector<std::uint32_t> ids;
    for (const auto &[id, n] : g.nodes())
        ids.push_back(id.v);
    REQUIRE(ids == std::vector<std::uint32_t>{3, 7, 8, 9});
}

TEST_CASE("graph: fan-out order and reorder", "[graph]")
{
    Graph g;
    const NodeId s = g.add_node(NodeDef("src"));
    const NodeId a = g.add_node(NodeDef("a"));
    const NodeId b = g.add_node(NodeDef("b"));
    const NodeId c = g.add_node(NodeDef("c"));
    for (const NodeId t : {a, b, c}) {
        const auto r = g.connect(P(s), P(t));
        REQUIRE(r.has_value());
    }
    REQUIRE(targets(g, P(s)) == std::vector<NodeId>{a, b, c});
    REQUIRE(g.outgoing(P(s))[2].order == 2);

    REQUIRE(g.reorder(P(s), P(c), 0).has_value());
    REQUIRE(targets(g, P(s)) == std::vector<NodeId>{c, a, b});
    for (std::uint32_t i = 0; i < 3; ++i)
        REQUIRE(g.outgoing(P(s))[i].order == i); // renumbered 0..n

    REQUIRE(g.reorder(P(s), P(c), 1).has_value());
    REQUIRE(targets(g, P(s)) == std::vector<NodeId>{a, c, b});
    REQUIRE(g.reorder(P(s), P(a), 99).has_value()); // clamped to the end
    REQUIRE(targets(g, P(s)) == std::vector<NodeId>{c, b, a});

    const auto dup = g.connect(P(s), P(a));
    REQUIRE(dup.error().kind == GraphError::Kind::DuplicateConnection);
    REQUIRE(dup.error().message() == "connection already exists");
    REQUIRE(g.reorder(P(s), P(s), 0).error().kind == GraphError::Kind::NoConnection);
}

TEST_CASE("graph: connect order is per outlet", "[graph]")
{
    Graph g;
    const NodeId s = g.add_node(NodeDef("s"));
    const NodeId a = g.add_node(NodeDef("a"));
    REQUIRE(g.connect(P(s, 0), P(a)).value().order == 0);
    REQUIRE(g.connect(P(s, 1), P(a)).value().order == 0); // another outlet
    REQUIRE(g.connect(P(s, 0), P(a, 1)).value().order == 1);
    // max + 1, not count: a gap stays a gap
    REQUIRE(g.set_order(P(s, 0), P(a, 1), 10).has_value());
    REQUIRE(g.connect(P(s, 0), P(a, 2)).value().order == 11);
    REQUIRE(g.disconnect(P(s, 0), P(a, 2)).has_value());
    REQUIRE(g.connect(P(s, 0), P(a, 2)).value().order == 11);
}

TEST_CASE("graph: connect checks nodes, not ports", "[graph]")
{
    Graph g;
    const NodeId a = g.add_node(NodeDef("a"));
    REQUIRE(g.connect(P(a, 500), P(a, 900)).has_value()); // ports are the engine's business
    const NodeId ghost{42};
    const auto r = g.connect(P(a), P(ghost));
    REQUIRE(r.error().kind == GraphError::Kind::NoNode);
    REQUIRE(r.error().node == ghost);
    REQUIRE(r.error().message() == "no node #42");
    REQUIRE(g.connect(P(ghost), P(a)).error().node == ghost);
    REQUIRE(g.insert_connection({P(a), P(ghost), 0}).error().kind == GraphError::Kind::NoNode);
}

TEST_CASE("graph: removing a node drops its connections", "[graph]")
{
    Graph g;
    const NodeId a = g.add_node(NodeDef("a"));
    const NodeId b = g.add_node(NodeDef("b"));
    const NodeId c = g.add_node(NodeDef("c"));
    REQUIRE(g.connect(P(a), P(b)).has_value());
    REQUIRE(g.connect(P(b), P(c)).has_value());
    REQUIRE(g.connect(P(a), P(c)).has_value());
    const auto removed = g.remove_node(b);
    REQUIRE(removed.has_value());
    REQUIRE(removed->ty == "b");
    REQUIRE(g.connections().size() == 1);
    REQUIRE(g.connections()[0].to.node == c);
    REQUIRE(g.connect(P(a), P(b)).error().kind == GraphError::Kind::NoNode);
    REQUIRE(g.remove_node(b).error().message() == "no node #2");
}

TEST_CASE("graph: disconnect, set_order, insert_connection", "[graph]")
{
    Graph g;
    const NodeId a = g.add_node(NodeDef("a"));
    const NodeId b = g.add_node(NodeDef("b"));
    REQUIRE(g.insert_connection({P(a), P(b), 5}).has_value());
    REQUIRE(g.insert_connection({P(a), P(b), 6}).error().kind ==
            GraphError::Kind::DuplicateConnection);
    REQUIRE(g.connections()[0].order == 5);
    REQUIRE(g.set_order(P(a), P(b), 1).has_value());
    REQUIRE(g.connections()[0].order == 1);
    REQUIRE(g.set_order(P(b), P(a), 1).error().kind == GraphError::Kind::NoConnection);
    REQUIRE(g.disconnect(P(a), P(b)).has_value());
    const auto r = g.disconnect(P(a), P(b));
    REQUIRE(r.error().kind == GraphError::Kind::NoConnection);
    REQUIRE(r.error().message() == "no such connection");
}

TEST_CASE("graph: outgoing and sorted_connections order", "[graph]")
{
    Graph g;
    const NodeId a = g.add_node(NodeDef("a"));
    const NodeId b = g.add_node(NodeDef("b"));
    const NodeId c = g.add_node(NodeDef("c"));
    // Ties on order are broken by target
    REQUIRE(g.insert_connection({P(b, 1), P(c), 0}).has_value());
    REQUIRE(g.insert_connection({P(a, 1), P(c, 1), 0}).has_value());
    REQUIRE(g.insert_connection({P(a, 1), P(b, 0), 0}).has_value());
    REQUIRE(g.insert_connection({P(a, 0), P(c), 3}).has_value());
    REQUIRE(g.insert_connection({P(a, 0), P(b), 2}).has_value());
    const auto s = g.sorted_connections();
    REQUIRE(s.size() == 5);
    REQUIRE(s[0].from == P(a, 0));
    REQUIRE(s[0].to == P(b));
    REQUIRE(s[1].to == P(c));
    REQUIRE(s[2].to == P(b, 0)); // (a,1): target (b,0) before (c,1)
    REQUIRE(s[3].to == P(c, 1));
    REQUIRE(s[4].from == P(b, 1));
    // The stored order is untouched
    REQUIRE(g.connections()[0].from == P(b, 1));
}

TEST_CASE("graph: retain_connections returns the removed ones", "[graph]")
{
    Graph g;
    const NodeId a = g.add_node(NodeDef("a"));
    const NodeId b = g.add_node(NodeDef("b"));
    REQUIRE(g.connect(P(a, 0), P(b)).has_value());
    REQUIRE(g.connect(P(a, 1), P(b)).has_value());
    REQUIRE(g.connect(P(a, 2), P(b)).has_value());
    const auto removed = g.retain_connections([](const Connection &c) { return c.from.port != 1; });
    REQUIRE(removed.size() == 1);
    REQUIRE(removed[0].from.port == 1);
    REQUIRE(g.connections().size() == 2);
}

TEST_CASE("graph: copies are independent values", "[graph]")
{
    Graph g;
    const NodeId a = g.add_node(NodeDef("a"));
    const NodeId b = g.add_node(NodeDef("b"));
    REQUIRE(g.connect(P(a), P(b)).has_value());
    const Graph before = g;
    REQUIRE(g == before);
    g.node_mut(a)->ty = "changed";
    REQUIRE_FALSE(g == before);
    REQUIRE(before.node(a)->ty == "a");
    REQUIRE(g.remove_node(b).has_value());
    REQUIRE(before.connections().size() == 1);
    // next_id takes part in equality: the history of ids matters
    Graph h1, h2;
    h1.add_node(NodeDef("x"));
    const NodeId t = h2.add_node(NodeDef("x"));
    REQUIRE(h1 == h2);
    REQUIRE(h2.remove_node(t).has_value());
    h2.add_node(NodeDef("x"));
    REQUIRE_FALSE(h1 == h2);
}

TEST_CASE("graph: embedded subpatch compares deeply", "[graph]")
{
    auto sub = std::make_shared<Graph>();
    sub->add_node(NodeDef("inlet"));
    NodeDef p("p");
    p.sub = sub;
    NodeDef q("p");
    q.sub = std::make_shared<Graph>(*sub);
    p.id = q.id = NodeId{1};
    REQUIRE(p == q);
    auto other = std::make_shared<Graph>(*sub);
    other->add_node(NodeDef("outlet"));
    q.sub = other;
    REQUIRE_FALSE(p == q);
    q.sub = nullptr;
    REQUIRE_FALSE(p == q);
}

TEST_CASE("graph: NodeDef::text leaves hidden attributes out", "[graph]")
{
    NodeDef d("metro", {Value::from(100)});
    d.attrs["autostart"] = Value::from(true);
    d.attrs["code"] = Value::string("print(1)");
    d.attrs["size"] = Value::list({Value::from(1), Value::from(2)});
    d.attrs["label"] = Value::string("m");
    REQUIRE(d.text() == "metro 100 @autostart @label \"m\"");
    REQUIRE(NodeDef("bang").text() == "bang");
    // Hidden attributes stay on the node
    REQUIRE(d.attrs.size() == 4);
}
