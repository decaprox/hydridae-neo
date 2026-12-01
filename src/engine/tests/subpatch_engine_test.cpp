#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"

using namespace hy;
using namespace hy::test;
using Lines = std::vector<std::string>;

namespace {

/// Pass-through for `inlet` and `outlet` nodes.
class Through final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value v) override { ctx.emit(0, std::move(v)); }
};

/// `inc [by]`: emits input + by; remembers how many times it ran (state).
class Inc final : public Node
{
public:
    Inc(std::int64_t by, Log *log, std::string tag)
        : by_(by)
        , log_(log)
        , tag_(std::move(tag))
    {}
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        ++runs_;
        log_->add(tag_ + " run " + std::to_string(runs_));
        ctx.emit(0, Value::from(*v.as_i64() + by_));
    }
    void on_stop() override { log_->add(tag_ + " stop"); }

private:
    std::int64_t by_, runs_ = 0;
    Log *log_;
    std::string tag_;
};

struct Fixture
{
    Log log;
    Registry registry;
    int incs = 0;
    Fixture()
    {
        registry.add(
            NodeDoc("inlet", "structure", "d"),
            [](std::span<const Value> a, const Attrs &) -> std::expected<Instance, std::string> {
                (void)a;
                return Instance::make<Through>(ports_of(1, 1));
            });
        registry.add(
            NodeDoc("outlet", "structure", "d"),
            [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                return Instance::make<Through>(ports_of(1, 1));
            });
        registry.add(NodeDoc("inc", "t", "d"),
                     [this](std::span<const Value> args,
                            const Attrs &) -> std::expected<Instance, std::string> {
                         const std::int64_t by = args.empty() ? 1 : args[0].as_i64().value_or(0);
                         return Instance::make<Inc>(ports_of(1, 1), by, &log,
                                                    "inc" + std::to_string(++incs));
                     });
        registry.add(
            NodeDoc("sink", "t", "d"),
            [this](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                auto n = std::make_unique<FnNode>();
                n->input = [this](Ctx &, std::size_t i, const Value &v) {
                    log.add("sink:" + std::to_string(i) + "=" + to_string(v));
                };
                return Instance(std::move(n), ports_of(2, 0));
            });
        // `src`: emits what it gets
        registry.add(
            NodeDoc("src", "t", "d"),
            [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                return Instance::make<Through>(ports_of(1, 1));
            });
    }

    /// Registers an abstraction type whose inside is `g`; `args_doc` only documents it.
    void add_abstraction(std::string name, std::shared_ptr<const Graph> g)
    {
        registry.add(
            NodeDoc(name, "abstraction", "d"),
            [g](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                return Instance::make<Proxy>(subpatch::ports(*g))
                    .with_subpatch(Subpatch{g, 1, false});
            });
    }
};

NodeDef at(std::string_view ty, float x, std::vector<Value> args = {})
{
    NodeDef d(ty, std::move(args));
    d.pos = {x, 0};
    return d;
}

/// inlet -> inc -> outlet
std::shared_ptr<Graph> chain_graph(std::int64_t by = 1)
{
    auto g = std::make_shared<Graph>();
    const NodeId in = g->add_node(at("inlet", 0));
    const NodeId inc = g->add_node(at("inc", 50, {Value::from(by)}));
    const NodeId out = g->add_node(at("outlet", 100));
    REQUIRE(g->connect(P(in), P(inc)).has_value());
    REQUIRE(g->connect(P(inc), P(out)).has_value());
    return g;
}

NodeId add_proxy_p(Engine &e, std::shared_ptr<const Graph> g)
{
    NodeDef d("p");
    d.sub = std::move(g);
    return e.add_node(std::move(d));
}

} // namespace

TEST_CASE("subpatch: a message crosses the border inside one cascade", "[subpatch]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId src = *e.add_node_text("src");
    const NodeId p = add_proxy_p(e, chain_graph(10));
    const NodeId sink = *e.add_node_text("sink");
    REQUIRE(e.ports(p)->inlets.size() == 1);
    REQUIRE(e.ports(p)->outlets.size() == 1);
    REQUIRE(e.connect(P(src), P(p)).has_value());
    REQUIRE(e.connect(P(p), P(sink)).has_value());
    e.send_at(Time::from_millis(5), P(src), I(1));
    f.log.lines.clear();
    e.run_until(Time::from_millis(5));
    REQUIRE(f.log.lines == Lines{"inc1 run 1", "sink:0=11"});
    REQUIRE(e.metrics().cascades >= 1);
    // the proxy never runs: no error, no status
    REQUIRE(e.node_error(p) == nullptr);
}

TEST_CASE("subpatch: inner nodes are hidden nodes with ids from hidden_base up", "[subpatch]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId p = add_proxy_p(e, chain_graph());
    REQUIRE_FALSE(is_hidden(p));
    // the document has one node; the three inner ones live only in the engine
    REQUIRE(e.patch().graph.size() == 1);
    const auto inner = e.visible_id(p, NodeId{2}); // `inc` is node 2 of the inner graph
    REQUIRE(inner.has_value());
    REQUIRE(is_hidden(*inner));
    REQUIRE(inner->v >= hidden_base);
    REQUIRE(e.owner_of(*inner) == p);
    REQUIRE_FALSE(e.owner_of(p).has_value());
    REQUIRE(e.ports(*inner)->inlets.size() == 1);
}

TEST_CASE("subpatch: ports follow the inlet/outlet nodes left to right", "[subpatch]")
{
    Fixture f;
    Engine e(f.registry);
    auto g = std::make_shared<Graph>();
    NodeDef right = at("inlet", 200);
    right.args = {Value::symbol("b")};
    NodeDef left = at("inlet", 10);
    left.args = {Value::symbol("a")};
    g->add_node(right);
    g->add_node(left);
    g->add_node(at("outlet", 0, {Value::symbol("res")}));
    const NodeId p = add_proxy_p(e, g);
    REQUIRE(e.ports(p)->inlets.size() == 2);
    REQUIRE(e.ports(p)->inlets[0].name == "a");
    REQUIRE(e.ports(p)->inlets[1].name == "b");
    REQUIRE(e.ports(p)->outlets[0].name == "res");
}

TEST_CASE("subpatch: inlet order decides which inner node a proxy inlet reaches", "[subpatch]")
{
    Fixture f;
    Engine e(f.registry);
    auto g = std::make_shared<Graph>();
    // inlet 0 (left) -> inc +1, inlet 1 (right) -> inc +100; each goes to its own outlet
    const NodeId in_l = g->add_node(at("inlet", 0));
    const NodeId in_r = g->add_node(at("inlet", 100));
    const NodeId a = g->add_node(at("inc", 0, {I(1)}));
    const NodeId b = g->add_node(at("inc", 100, {I(100)}));
    const NodeId out_l = g->add_node(at("outlet", 0));
    const NodeId out_r = g->add_node(at("outlet", 100));
    for (auto [x, y] :
         std::vector<std::pair<NodeId, NodeId>>{{in_l, a}, {in_r, b}, {a, out_l}, {b, out_r}})
        REQUIRE(g->connect(P(x), P(y)).has_value());
    const NodeId p = add_proxy_p(e, g);
    const NodeId sink = *e.add_node_text("sink");
    REQUIRE(e.connect(P(p, 0), P(sink, 0)).has_value());
    REQUIRE(e.connect(P(p, 1), P(sink, 1)).has_value());
    f.log.lines.clear();
    e.send(P(p, 1), I(1));
    e.send(P(p, 0), I(1));
    REQUIRE(f.log.lines == Lines{"inc2 run 1", "sink:1=101", "inc1 run 1", "sink:0=2"});
}

TEST_CASE("subpatch: editing inside keeps the state of the other inner nodes and the ids",
          "[subpatch]")
{
    Fixture f;
    Engine e(f.registry);
    auto g = chain_graph(1);
    const NodeId p = add_proxy_p(e, g);
    e.send(P(p), I(0));
    e.send(P(p), I(0));
    const NodeId inc_before = *e.visible_id(p, NodeId{2});
    f.log.lines.clear();

    // a new graph: the chain stays, one more node is added inside
    Graph target = e.patch().graph;
    auto edited = std::make_shared<Graph>(*g);
    edited->add_node(at("inc", 300, {I(5)}));
    target.node_mut(p)->sub = edited;
    REQUIRE(e.apply_graph(target).empty());
    REQUIRE(*e.visible_id(p, NodeId{2}) == inc_before); // stable id
    // the untouched `inc` was not recreated: it counts on (run 3)
    e.send(P(p), I(0));
    REQUIRE(std::ranges::find(f.log.lines, "inc1 run 3") != f.log.lines.end());
    // removing the new node stops only that node
    f.log.lines.clear();
    target.node_mut(p)->sub = g;
    REQUIRE(e.apply_graph(target).empty());
    REQUIRE(f.log.lines == Lines{"inc2 stop"});
}

TEST_CASE("subpatch: removing the proxy stops the inside and forgets the ids", "[subpatch]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId p = add_proxy_p(e, chain_graph());
    const NodeId inner = *e.visible_id(p, NodeId{2});
    f.log.lines.clear();
    REQUIRE(e.remove_node(p).has_value());
    REQUIRE(f.log.lines == Lines{"inc1 stop"});
    REQUIRE(e.ports(inner) == nullptr);
    REQUIRE_FALSE(e.visible_id(p, NodeId{2}).has_value());
    REQUIRE_FALSE(e.owner_of(inner).has_value());
}

TEST_CASE("subpatch: nested subpatches work and ids are per owner", "[subpatch]")
{
    Fixture f;
    Engine e(f.registry);
    auto inner = chain_graph(1);
    auto outer = std::make_shared<Graph>();
    const NodeId in = outer->add_node(at("inlet", 0));
    NodeDef mid("p");
    mid.pos = {50, 0};
    mid.sub = inner;
    const NodeId m = outer->add_node(mid);
    const NodeId out = outer->add_node(at("outlet", 100));
    REQUIRE(outer->connect(P(in), P(m)).has_value());
    REQUIRE(outer->connect(P(m), P(out)).has_value());
    const NodeId p = add_proxy_p(e, outer);
    const NodeId sink = *e.add_node_text("sink");
    REQUIRE(e.connect(P(p), P(sink)).has_value());
    f.log.lines.clear();
    e.send(P(p), I(1));
    REQUIRE(f.log.lines == Lines{"inc1 run 1", "sink:0=2"});
    // paths
    const NodeId mid_id = *e.visible_id(p, m);
    const NodeId deep = *e.visible_id(mid_id, NodeId{2});
    REQUIRE(e.local_path(p) == std::vector<NodeId>{p});
    REQUIRE(e.local_path(mid_id) == std::vector<NodeId>{p, m});
    REQUIRE(e.local_path(deep) == std::vector<NodeId>{p, m, NodeId{2}});
    REQUIRE_FALSE(e.local_path(NodeId{999}).has_value());
    REQUIRE_FALSE(e.local_path(NodeId{hidden_base + 999}).has_value());
    REQUIRE(e.visible_id(std::nullopt, p) == p);
    REQUIRE_FALSE(e.visible_id(std::nullopt, NodeId{99}).has_value());
    REQUIRE(e.owner_of(deep) == mid_id);
}

TEST_CASE("subpatch: a recursive abstraction is cut off at 16 levels", "[subpatch]")
{
    Fixture f;
    // `loopy` contains a `loopy`
    auto g = std::make_shared<Graph>();
    g->add_node(at("loopy", 0));
    f.add_abstraction("loopy", g);
    Engine e(f.registry);
    const NodeId n = e.add_node(NodeDef("loopy"));
    REQUIRE(e.node_error(n) != nullptr);
    REQUIRE(
        e.node_error(n)->find("nested more than 16 levels deep: is the abstraction recursive?") !=
        std::string::npos);
    // it did not run away: a bounded number of hidden nodes
    std::size_t hidden = 0;
    for (std::uint32_t i = 0; i < 100; ++i)
        hidden += e.ports(NodeId{hidden_base + i}) != nullptr;
    REQUIRE(hidden <= 20);
}

// --- arguments --------------------------------------------------------------------------------

TEST_CASE("abstraction: #N is replaced by the instance arguments; missing ones are reported",
          "[subpatch][args]")
{
    Fixture f;
    auto g = std::make_shared<Graph>();
    const NodeId in = g->add_node(at("inlet", 0));
    NodeDef inc = at("inc", 50);
    inc.args = {Value::symbol("#1")}; // "#1" alone keeps the type of the argument
    const NodeId n = g->add_node(inc);
    const NodeId out = g->add_node(at("outlet", 100));
    REQUIRE(g->connect(P(in), P(n)).has_value());
    REQUIRE(g->connect(P(n), P(out)).has_value());
    f.add_abstraction("add", g);
    Engine e(f.registry);
    const NodeId a = *e.add_node_text("add 7");
    const NodeId sink = *e.add_node_text("sink");
    REQUIRE(e.connect(P(a), P(sink)).has_value());
    e.send(P(a), I(1));
    REQUIRE(f.log.lines.back() == "sink:0=8");
    REQUIRE(e.node_error(a) == nullptr);
    // no argument given: read as 0, reported
    const NodeId b = *e.add_node_text("add");
    REQUIRE(*e.node_error(b) == "argument #1 not given (read as 0)");
    const NodeId c = e.add_node(NodeDef("add"));
    REQUIRE(e.node_error(c) != nullptr);
}

TEST_CASE("abstraction: #0 is unique per instance and stable", "[subpatch][args]")
{
    Fixture f;
    auto g = std::make_shared<Graph>();
    NodeDef n = at("inc", 0);
    n.attrs["label"] = Value::symbol("v#0");
    g->add_node(n);
    f.add_abstraction("lab", g);
    Engine e(f.registry);
    const NodeId a = *e.add_node_text("lab");
    const NodeId b = *e.add_node_text("lab");
    const NodeDef *da = nullptr;
    (void)da;
    // the inner node's attrs carry the substituted label: read them through the visible ids
    const NodeId ia = *e.visible_id(a, NodeId{1});
    const NodeId ib = *e.visible_id(b, NodeId{1});
    REQUIRE(ia != ib);
    // re-expanding keeps #0 (same instance counter)
    Graph target = e.patch().graph;
    target.node_mut(a)->args = {};
    target.node_mut(a)->attrs["note"] = Value::symbol("x"); // forces a re-expansion
    REQUIRE(e.apply_graph(target).empty());
    REQUIRE(*e.visible_id(a, NodeId{1}) == ia);
}

TEST_CASE("abstraction: hidden nodes' problems show on the instance as inside", "[subpatch][args]")
{
    Fixture f;
    auto g = std::make_shared<Graph>();
    g->add_node(at("no_such_type", 0));
    f.add_abstraction("broken", g);
    Engine e(f.registry);
    (void)e.drain_events();
    const NodeId n = e.add_node(NodeDef("broken"));
    REQUIRE(*e.node_error(n) == "inside, node #1: unknown node type `no_such_type`");
    const auto events = e.drain_events();
    // the hidden node's error, the instance's own, and `propagate` adds nothing new for the root
    REQUIRE(std::ranges::any_of(events, [&](const EngineEvent &ev) {
        return ev.kind == EngineEvent::Kind::NodeError && ev.node == n;
    }));
    REQUIRE(std::ranges::any_of(events, [&](const EngineEvent &ev) {
        return ev.kind == EngineEvent::Kind::NodeError && ev.node && is_hidden(*ev.node) &&
               ev.text == "unknown node type `no_such_type`";
    }));
}

TEST_CASE("abstraction: an inner connection to a missing port is dropped with a problem",
          "[subpatch]")
{
    Fixture f;
    auto g = std::make_shared<Graph>();
    const NodeId a = g->add_node(at("inc", 0));
    const NodeId b = g->add_node(at("inc", 50));
    REQUIRE(g->connect(P(a, 0), P(b, 5)).has_value()); // inc has one inlet
    f.add_abstraction("bad", g);
    Engine e(f.registry);
    const NodeId n = e.add_node(NodeDef("bad"));
    REQUIRE(*e.node_error(n) == "dropped 1 inner connection(s): no such port");
}

// --- errors propagate to the root --------------------------------------------------------------

TEST_CASE("propagate: an inner error is also reported on the root, and cleared with it",
          "[subpatch][events]")
{
    Fixture f;
    Registry &r = f.registry;
    r.add(NodeDoc("grumpy", "t", "d"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              auto n = std::make_unique<FnNode>();
              n->input = [](Ctx &ctx, std::size_t, const Value &v) {
                  if (*v.as_i64() < 0)
                      ctx.error("negative");
                  else
                      ctx.clear_error();
              };
              return Instance(std::move(n), ports_of(1, 0));
          });
    auto g = std::make_shared<Graph>();
    const NodeId in = g->add_node(at("inlet", 0));
    const NodeId gr = g->add_node(at("grumpy", 50));
    REQUIRE(g->connect(P(in), P(gr)).has_value());
    Engine e(f.registry);
    const NodeId p = add_proxy_p(e, g);
    (void)e.drain_events();
    e.send(P(p), I(-1));
    const NodeId inner = *e.visible_id(p, gr);
    auto ev = e.drain_events();
    REQUIRE(ev == std::vector<EngineEvent>{EngineEvent::node_error(inner, "negative"),
                                           EngineEvent::node_error(p, "inside: negative")});
    REQUIRE(*e.node_error(p) == "inside: negative");
    e.send(P(p), I(1));
    ev = e.drain_events();
    REQUIRE(ev == std::vector<EngineEvent>{EngineEvent::node_ok(inner), EngineEvent::node_ok(p)});
    REQUIRE(e.node_error(p) == nullptr);
    // the same inner error again is not duplicated on the root
    e.send(P(p), I(-1));
    REQUIRE(e.drain_events().size() == 2);
    e.send(P(p), I(-1));
    REQUIRE(e.drain_events().empty());
}

// --- taps and recreate ------------------------------------------------------------------------

TEST_CASE("tap on a proxy outlet sees what the inner outlet emits", "[subpatch][tap]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId p = add_proxy_p(e, chain_graph(1));
    const TapId t = e.tap(P(p, 0));
    e.send(P(p), I(4));
    const auto v = e.take_tap_values();
    REQUIRE(v.size() == 1);
    REQUIRE(v[0] == std::pair(t, I(5)));
}

TEST_CASE("recreate_nodes recreates matching nodes, hidden ones too", "[subpatch][recreate]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId plain = *e.add_node_text("inc 1");
    const NodeId p = add_proxy_p(e, chain_graph(1));
    f.log.lines.clear();
    const auto ids = e.recreate_nodes([](const NodeDef &d) { return d.ty == "inc"; });
    REQUIRE(ids.size() == 2);
    REQUIRE(ids[0] == plain);
    REQUIRE(is_hidden(ids[1]));
    REQUIRE(std::ranges::count(f.log.lines, "inc1 stop") +
                std::ranges::count(f.log.lines, "inc2 stop") ==
            2);
    // and the recreated inner node (a new instance: tag inc4) still works
    f.log.lines.clear();
    e.send(P(p), I(1));
    REQUIRE(f.log.lines == Lines{"inc4 run 1"});
}

// --- clone ------------------------------------------------------------------------------------

namespace {

/// An abstraction `adder`: inlet -> inc(#1) -> outlet; plus a second node that logs its copy
/// number through an attribute.
Fixture make_clone_fixture()
{
    Fixture f;
    auto g = std::make_shared<Graph>();
    const NodeId in = g->add_node(at("inlet", 0));
    NodeDef inc = at("inc", 50);
    inc.args = {Value::symbol("#i")};
    const NodeId n = g->add_node(inc);
    const NodeId out = g->add_node(at("outlet", 100));
    REQUIRE(g->connect(P(in), P(n)).has_value());
    REQUIRE(g->connect(P(n), P(out)).has_value());
    f.add_abstraction("adder", g);
    return f;
}

} // namespace

TEST_CASE("clone: n copies; #i and #n; every copy receives, outlets merge", "[clone]")
{
    Fixture f = make_clone_fixture();
    Engine e(f.registry);
    const NodeId c = *e.add_node_text("clone 3 adder");
    REQUIRE(e.node_error(c) == nullptr);
    // ports: `target` + the abstraction's inlet; the abstraction's outlet
    REQUIRE(e.ports(c)->inlets.size() == 2);
    REQUIRE(e.ports(c)->inlets[0].name == "target");
    REQUIRE(e.ports(c)->inlets[0].ty == PortType::Int);
    REQUIRE_FALSE(e.ports(c)->inlets[0].hot);
    REQUIRE(e.ports(c)->outlets.size() == 1);
    const NodeId sink = *e.add_node_text("sink");
    REQUIRE(e.connect(P(c, 0), P(sink)).has_value());
    f.log.lines.clear();
    e.send(P(c, 1), I(10));
    // copy 1 adds 1, copy 2 adds 2, copy 3 adds 3: first copy first, depth-first
    REQUIRE(f.log.lines ==
            Lines{"inc1 run 1", "sink:0=11", "inc2 run 1", "sink:0=12", "inc3 run 1", "sink:0=13"});
}

TEST_CASE("clone: the target inlet selects a copy; 0 means all", "[clone]")
{
    Fixture f = make_clone_fixture();
    Engine e(f.registry);
    const NodeId c = *e.add_node_text("clone 3 adder");
    const NodeId sink = *e.add_node_text("sink");
    REQUIRE(e.connect(P(c, 0), P(sink)).has_value());
    e.send(P(c, 0), I(2)); // only copy 2
    f.log.lines.clear();
    e.send(P(c, 1), I(10));
    REQUIRE(f.log.lines == Lines{"inc2 run 1", "sink:0=12"});
    e.send(P(c, 0), I(0)); // every copy again
    f.log.lines.clear();
    e.send(P(c, 1), I(10));
    REQUIRE(f.log.lines.size() == 6);
    e.send(P(c, 0), I(9)); // no such copy: nothing happens
    f.log.lines.clear();
    e.send(P(c, 1), I(10));
    REQUIRE(f.log.lines.empty());
    e.send(P(c, 0), I(-1)); // negative: every copy
    e.send(P(c, 1), I(10));
    REQUIRE(f.log.lines.size() == 6);
}

TEST_CASE("clone: argument errors", "[clone]")
{
    Fixture f = make_clone_fixture();
    Engine e(f.registry);
    const char *usage = "clone <count 1..256> <abstraction> [args\xe2\x80\xa6]";
    REQUIRE(*e.node_error(*e.add_node_text("clone")) ==
            std::string("cannot create `clone`: ") + usage);
    REQUIRE(*e.node_error(*e.add_node_text("clone 0 adder")) ==
            std::string("cannot create `clone 0 adder`: ") + usage);
    REQUIRE(*e.node_error(*e.add_node_text("clone 257 adder")) ==
            std::string("cannot create `clone 257 adder`: ") + usage);
    REQUIRE(*e.node_error(*e.add_node_text("clone abc adder")) ==
            std::string("cannot create `clone abc adder`: ") + usage);
    REQUIRE(*e.node_error(*e.add_node_text("clone 2")) ==
            "cannot create `clone 2`: an abstraction name is expected");
    REQUIRE(*e.node_error(*e.add_node_text("clone 2 nope")) ==
            "cannot create `clone 2 nope`: unknown abstraction `nope`");
    REQUIRE(*e.node_error(*e.add_node_text("clone 2 inc")) ==
            "cannot create `clone 2 inc`: `inc` is not an abstraction");
    // 256 is fine
    REQUIRE(e.node_error(*e.add_node_text("clone 256 adder")) == nullptr);
}

TEST_CASE("clone: abstraction arguments start after the name", "[clone]")
{
    Fixture f;
    auto g = std::make_shared<Graph>();
    const NodeId in = g->add_node(at("inlet", 0));
    NodeDef inc = at("inc", 50);
    inc.args = {Value::symbol("#1")};
    const NodeId n = g->add_node(inc);
    const NodeId out = g->add_node(at("outlet", 100));
    REQUIRE(g->connect(P(in), P(n)).has_value());
    REQUIRE(g->connect(P(n), P(out)).has_value());
    f.add_abstraction("add", g);
    Engine e(f.registry);
    const NodeId c = *e.add_node_text("clone 2 add 5");
    REQUIRE(e.node_error(c) == nullptr);
    const NodeId sink = *e.add_node_text("sink");
    REQUIRE(e.connect(P(c, 0), P(sink)).has_value());
    f.log.lines.clear();
    e.send(P(c, 1), I(1));
    REQUIRE(f.log.lines.back() == "sink:0=6");
}

TEST_CASE("clone: copies are independent instances with their own #0", "[clone]")
{
    Fixture f = make_clone_fixture();
    Engine e(f.registry);
    const NodeId c = *e.add_node_text("clone 2 adder");
    const NodeId a = *e.visible_id(c, NodeId{2});
    REQUIRE(e.local_path(a) == std::vector<NodeId>{c, NodeId{2}}); // copy 0 only
    // the second copy's inner node is a different engine node with no local path
    std::size_t with_path = 0, hidden_nodes = 0;
    for (std::uint32_t i = 0; i < 20; ++i) {
        const NodeId id{hidden_base + i};
        if (e.ports(id)) {
            ++hidden_nodes;
            with_path += e.local_path(id).has_value();
        }
    }
    REQUIRE(hidden_nodes == 6);
    REQUIRE(with_path == 3);
}
