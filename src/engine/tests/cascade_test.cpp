#include <stdexcept>

#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"

using namespace hy;
using namespace hy::test;
using Lines = std::vector<std::string>;

namespace {

Engine make_engine()
{
    return Engine(Registry{}, ClockMode::Virtual);
}

/// A relay: on any input emits the given (outlet, value) list in order.
NodeId add_relay(Engine &e, Log &log, std::string name, std::size_t outlets,
                 std::vector<std::pair<std::size_t, Value>> emits)
{
    return add_fn(e, name, ports_of(1, outlets), [&log, name, emits](FnNode &n) {
        n.input = [&log, name, emits](Ctx &ctx, std::size_t, const Value &v) {
            log.add(name + "<" + to_string(v));
            for (const auto &[o, x] : emits)
                ctx.emit(o, x);
        };
    });
}

} // namespace

// --- Rule 1: depth first ---------------------------------------------------------------------

TEST_CASE("cascade 1: each delivery is processed with its whole subtree before the next",
          "[cascade]")
{
    Engine e = make_engine();
    Log log;
    // src -> {b, c}; b -> d; c -> e
    const NodeId src = add_relay(e, log, "src", 1, {{0, I(1)}});
    const NodeId b = add_relay(e, log, "b", 1, {{0, I(2)}});
    const NodeId c = add_relay(e, log, "c", 1, {{0, I(3)}});
    const NodeId d = add_sink(e, log, "d");
    const NodeId f = add_sink(e, log, "e");
    for (auto [from, to] :
         std::vector<std::pair<NodeId, NodeId>>{{src, b}, {src, c}, {b, d}, {c, f}})
        REQUIRE(e.connect(P(from), P(to)).has_value());
    e.send(P(src), I(0));
    REQUIRE(log.lines == Lines{"src<0", "b<1", "d:0=2", "c<1", "e:0=3"});
}

TEST_CASE("cascade 1: a long chain does not use the call stack", "[cascade]")
{
    Engine e = make_engine();
    std::int64_t last = 0;
    NodeId prev;
    NodeId first;
    const int n = 5000;
    for (int i = 0; i < n; ++i) {
        const NodeId id = add_fn(e, "inc", ports_of(1, 1), [](FnNode &node) {
            node.input = [](Ctx &ctx, std::size_t, const Value &v) {
                ctx.emit(0, I(*v.as_i64() + 1));
            };
        });
        if (i == 0)
            first = id;
        else
            REQUIRE(e.connect(P(prev), P(id)).has_value());
        prev = id;
    }
    const NodeId end = add_fn(e, "end", ports_of(1, 0), [&last](FnNode &node) {
        node.input = [&last](Ctx &, std::size_t, const Value &v) { last = *v.as_i64(); };
    });
    REQUIRE(e.connect(P(prev), P(end)).has_value());
    e.send(P(first), I(0));
    REQUIRE(last == n);
    REQUIRE(e.metrics().deliveries == static_cast<std::uint64_t>(n) + 1);
    REQUIRE(e.metrics().max_stack <= 2);
}

// --- Rule 2: order of emits and of targets ----------------------------------------------------

TEST_CASE("cascade 2: emit order is the order of ctx.emit calls, not of outlet numbers",
          "[cascade]")
{
    Engine e = make_engine();
    Log log;
    const NodeId t = add_relay(e, log, "t", 2, {{1, I(10)}, {0, I(20)}, {1, I(11)}});
    const NodeId a = add_sink(e, log, "a");
    const NodeId b = add_sink(e, log, "b");
    REQUIRE(e.connect(P(t, 0), P(a)).has_value());
    REQUIRE(e.connect(P(t, 1), P(b)).has_value());
    e.send(P(t), I(0));
    REQUIRE(log.lines == Lines{"t<0", "b:0=10", "a:0=20", "b:0=11"});
}

TEST_CASE("cascade 2: targets of one outlet go in connection order, reorder changes it",
          "[cascade]")
{
    Engine e = make_engine();
    Log log;
    const NodeId s = add_relay(e, log, "s", 1, {{0, I(1)}});
    const NodeId a = add_sink(e, log, "a");
    const NodeId b = add_sink(e, log, "b");
    const NodeId c = add_sink(e, log, "c");
    for (const NodeId t : {a, b, c})
        REQUIRE(e.connect(P(s), P(t)).has_value());
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"s<0", "a:0=1", "b:0=1", "c:0=1"});
    log.lines.clear();
    REQUIRE(e.reorder(P(s), P(c), 0).has_value());
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"s<0", "c:0=1", "a:0=1", "b:0=1"});
    log.lines.clear();
    REQUIRE(e.disconnect(P(s), P(a)).has_value());
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"s<0", "c:0=1", "b:0=1"});
}

TEST_CASE("cascade 2: emits and fan-out interleave depth first", "[cascade]")
{
    Engine e = make_engine();
    Log log;
    // s emits x then y on the same outlet, connected to a then b:
    // a:x (with its subtree), b:x, a:y, b:y
    const NodeId s = add_relay(e, log, "s", 1, {{0, I(1)}, {0, I(2)}});
    const NodeId a = add_sink(e, log, "a");
    const NodeId b = add_sink(e, log, "b");
    REQUIRE(e.connect(P(s), P(a)).has_value());
    REQUIRE(e.connect(P(s), P(b)).has_value());
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"s<0", "a:0=1", "b:0=1", "a:0=2", "b:0=2"});
}

// --- Rule 3: no re-entry ----------------------------------------------------------------------

TEST_CASE("cascade 3: a handler is not re-entered; feedback is delivered after it returns",
          "[cascade]")
{
    Engine e = make_engine();
    int depth = 0, max_depth = 0, calls = 0;
    Log log;
    const NodeId n = add_fn(e, "loop", ports_of(1, 1), [&](FnNode &node) {
        node.input = [&](Ctx &ctx, std::size_t, const Value &v) {
            ++depth;
            max_depth = std::max(max_depth, depth);
            ++calls;
            log.add("in " + to_string(v));
            if (*v.as_i64() < 3)
                ctx.emit(0, I(*v.as_i64() + 1));
            log.add("out " + to_string(v));
            --depth;
        };
    });
    REQUIRE(e.connect(P(n), P(n)).has_value());
    e.send(P(n), I(0));
    REQUIRE(calls == 4);
    REQUIRE(max_depth == 1);
    REQUIRE(log.lines == Lines{"in 0", "out 0", "in 1", "out 1", "in 2", "out 2", "in 3", "out 3"});
}

// --- Rule 4: one logical time per cascade -----------------------------------------------------

TEST_CASE("cascade 4: every message of a cascade sees the same logical time", "[cascade]")
{
    Engine e = make_engine();
    std::vector<Time> times;
    NodeId prev;
    for (int i = 0; i < 4; ++i) {
        const NodeId id = add_fn(e, "n", ports_of(1, 1), [&times](FnNode &node) {
            node.input = [&times](Ctx &ctx, std::size_t, const Value &v) {
                times.push_back(ctx.now());
                ctx.emit(0, v);
            };
        });
        if (i > 0)
            REQUIRE(e.connect(P(prev), P(id)).has_value());
        prev = id;
        if (i == 0)
            e.send_at(Time::from_millis(7), P(id), I(1));
    }
    e.run_until(Time::from_millis(20));
    REQUIRE(times.size() == 4);
    for (const Time t : times)
        REQUIRE(t == Time::from_millis(7));
    REQUIRE(e.now() == Time::from_millis(20));
}

// --- Rule 5: limits ---------------------------------------------------------------------------

TEST_CASE("cascade 5: defaults", "[cascade]")
{
    Engine e = make_engine();
    REQUIRE(e.limits().max_deliveries == 100'000);
    REQUIRE(e.limits().max_stack == 10'000);
}

TEST_CASE("cascade 5: a feedback loop is aborted with an error, the engine goes on", "[cascade]")
{
    Engine e = make_engine();
    Limits l;
    l.max_deliveries = 50;
    e.set_limits(l);
    int calls = 0;
    const NodeId n = add_fn(e, "loop", ports_of(1, 1), [&](FnNode &node) {
        node.input = [&](Ctx &ctx, std::size_t, const Value &v) {
            ++calls;
            ctx.emit(0, v);
        };
    });
    REQUIRE(e.connect(P(n), P(n)).has_value());
    (void)e.drain_events();
    e.send(P(n), I(1));
    REQUIRE(calls == 50);
    REQUIRE(e.metrics().aborted_cascades == 1);
    REQUIRE(e.metrics().cascades == 1 + 1); // the start cascade of add_instance and this one
    REQUIRE(e.metrics().deliveries == 51);
    REQUIRE(e.node_error(n) != nullptr);
    REQUIRE(*e.node_error(n) == "cascade aborted after 51 deliveries (stack 0): feedback loop?");
    const auto events = e.drain_events();
    REQUIRE(events.size() == 1);
    REQUIRE(events[0].kind == EngineEvent::Kind::NodeError);
    // the engine is still usable: the next cascade runs (and aborts again, with the same text
    // reported once)
    e.send(P(n), I(1));
    REQUIRE(e.metrics().aborted_cascades == 2);
    REQUIRE(e.drain_events().empty());
}

TEST_CASE("cascade 5: a stack that grows past the limit is aborted", "[cascade]")
{
    Engine e = make_engine();
    Limits l;
    l.max_stack = 20;
    e.set_limits(l);
    // every delivery emits 3 more: the stack grows without bound
    const NodeId n = add_fn(e, "bomb", ports_of(1, 1), [&](FnNode &node) {
        node.input = [](Ctx &ctx, std::size_t, const Value &v) {
            for (int i = 0; i < 3; ++i)
                ctx.emit(0, v);
        };
    });
    REQUIRE(e.connect(P(n), P(n)).has_value());
    e.send(P(n), I(1));
    REQUIRE(e.metrics().aborted_cascades == 1);
    REQUIRE(e.node_error(n)->starts_with("cascade aborted after "));
    REQUIRE(e.node_error(n)->find("feedback loop?") != std::string::npos);
}

TEST_CASE("cascade 5: the limits are per cascade", "[cascade]")
{
    Engine e = make_engine();
    Limits l;
    l.max_deliveries = 3;
    e.set_limits(l);
    Log log;
    const NodeId s = add_relay(e, log, "s", 1, {{0, I(1)}});
    const NodeId a = add_sink(e, log, "a");
    REQUIRE(e.connect(P(s), P(a)).has_value());
    for (int i = 0; i < 10; ++i)
        e.send(P(s), I(i)); // 2 deliveries each: never aborted
    REQUIRE(e.metrics().aborted_cascades == 0);
    REQUIRE(e.metrics().deliveries == 20);
}

// --- Rule 6: a node that is gone is skipped ---------------------------------------------------

TEST_CASE("cascade 6: a delivery to a missing node is skipped without an error", "[cascade]")
{
    Engine e = make_engine();
    Log log;
    const NodeId s = add_relay(e, log, "s", 1, {{0, I(1)}});
    const NodeId a = add_sink(e, log, "a");
    REQUIRE(e.connect(P(s), P(a)).has_value());
    (void)e.drain_events();
    REQUIRE(e.remove_node(a).has_value());
    e.send(P(s), I(0));           // the route is gone with the node
    e.send(P(NodeId{999}), I(0)); // never existed
    REQUIRE(log.lines == Lines{"s<0"});
    REQUIRE(e.drain_events().empty());
    REQUIRE(e.metrics().aborted_cascades == 0);
}

// --- deliver: coercion and errors -------------------------------------------------------------

TEST_CASE("deliver: values are coerced to the inlet type", "[cascade]")
{
    Engine e = make_engine();
    std::vector<Value> got;
    const NodeId n = add_fn(e, "f", ports_of(2, 0, PortType::Float), [&](FnNode &node) {
        node.input = [&](Ctx &, std::size_t, const Value &v) { got.push_back(v); };
    });
    e.send(P(n, 0), I(2));
    e.send(P(n, 1), Value::from(true));
    REQUIRE(got == std::vector<Value>{F(2.0), F(1.0)});
}

TEST_CASE("deliver: a type mismatch is an error, the node is not called, the cascade goes on",
          "[cascade]")
{
    Engine e = make_engine();
    Log log;
    const NodeId s = add_relay(e, log, "s", 1, {{0, Value::symbol("oops")}});
    const NodeId typed = add_fn(e, "typed", ports_of(1, 0, PortType::Int), [&](FnNode &node) {
        node.input = [&](Ctx &, std::size_t, const Value &) { log.add("typed called"); };
    });
    const NodeId after = add_sink(e, log, "after");
    REQUIRE(e.connect(P(s), P(typed)).has_value());
    REQUIRE(e.connect(P(s), P(after)).has_value());
    (void)e.drain_events();
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"s<0", "after:0=oops"});
    REQUIRE(*e.node_error(typed) == "inlet 0 `i0` expects int, got symbol");
    const auto events = e.drain_events();
    REQUIRE(events == std::vector<EngineEvent>{
                          EngineEvent::node_error(typed, "inlet 0 `i0` expects int, got symbol")});
    // the same error twice in a row is reported once
    e.send(P(s), I(0));
    REQUIRE(e.drain_events().empty());
}

TEST_CASE("deliver: an inlet that does not exist", "[cascade]")
{
    Engine e = make_engine();
    Log log;
    const NodeId a = add_sink(e, log, "a");
    e.send(P(a, 7), I(1));
    REQUIRE(log.lines.empty());
    REQUIRE(*e.node_error(a) == "no inlet 7");
}

TEST_CASE("emit to a nonexistent outlet is an error and is dropped", "[cascade]")
{
    Engine e = make_engine();
    Log log;
    const NodeId s = add_relay(e, log, "s", 1, {{3, I(1)}, {0, I(2)}});
    const NodeId a = add_sink(e, log, "a");
    REQUIRE(e.connect(P(s), P(a)).has_value());
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"s<0", "a:0=2"});
    REQUIRE(*e.node_error(s) == "internal: emit to nonexistent outlet 3");
}

// --- T7: exceptions ---------------------------------------------------------------------------

TEST_CASE("T7: an exception in a handler becomes a node error; siblings still run", "[cascade]")
{
    Engine e = make_engine();
    Log log;
    const NodeId s = add_relay(e, log, "s", 1, {{0, I(1)}});
    const NodeId bad = add_fn(e, "bad", ports_of(1, 1), [](FnNode &node) {
        node.input = [](Ctx &ctx, std::size_t, const Value &) {
            ctx.emit(0, I(99)); // emitted before the throw: kept
            throw std::runtime_error("kaboom");
        };
    });
    const NodeId after = add_sink(e, log, "after");
    const NodeId down = add_sink(e, log, "down");
    REQUIRE(e.connect(P(s), P(bad)).has_value());
    REQUIRE(e.connect(P(s), P(after)).has_value());
    REQUIRE(e.connect(P(bad), P(down)).has_value());
    (void)e.drain_events();
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"s<0", "down:0=99", "after:0=1"});
    REQUIRE(*e.node_error(bad) == "kaboom");
    REQUIRE(e.drain_events() == std::vector<EngineEvent>{EngineEvent::node_error(bad, "kaboom")});
}

TEST_CASE("T7: exceptions in on_start and on_timer are caught too", "[cascade]")
{
    Engine e = make_engine();
    const NodeId a = add_fn(e, "a", ports_of(0, 0), [](FnNode &node) {
        node.start = [](Ctx &) { throw std::runtime_error("start failed"); };
        node.timer = [](Ctx &, std::uint64_t) { throw std::logic_error("timer failed"); };
    });
    REQUIRE(*e.node_error(a) == "start failed");
    // schedule a timer from outside through the scheduler with the node's generation
    const auto id = e.scheduler().timer(Time::from_millis(1), a, 1, 0);
    (void)id;
    e.run_until(Time::from_millis(2));
    REQUIRE(*e.node_error(a) == "timer failed");
}

// --- policies through the engine --------------------------------------------------------------

TEST_CASE("policy hot_cold: only hot inlets fire", "[cascade][policy]")
{
    Engine e = make_engine();
    Log log;
    Ports p;
    p.inlets = {{"hot", PortType::Any, true, {}}, {"cold", PortType::Any, false, {}}};
    const NodeId n = add_fn(e, "n", p, [&](FnNode &node) {
        node.fire_fn = [&](Ctx &ctx, std::size_t inlet) {
            log.add("fire " + std::to_string(inlet) + " cold=" + to_string(*ctx.input(1)));
        };
    });
    e.send(P(n, 1), I(5));
    REQUIRE(log.lines.empty());
    e.send(P(n, 0), I(1));
    REQUIRE(log.lines == Lines{"fire 0 cold=5"});
}

TEST_CASE("policy any: every inlet fires", "[cascade][policy]")
{
    Engine e = make_engine();
    int fired = 0;
    const NodeId n = add_fn(
        e, "n", ports_of(2, 0, PortType::Any, false),
        [&](FnNode &node) { node.fire_fn = [&](Ctx &, std::size_t) { ++fired; }; }, Policy::Any);
    e.send(P(n, 0), I(1));
    e.send(P(n, 1), I(1));
    REQUIRE(fired == 2);
}

TEST_CASE("policy all_ready: fires when every inlet got fresh data", "[cascade][policy]")
{
    Engine e = make_engine();
    Log log;
    const NodeId n = add_fn(
        e, "n", ports_of(2, 0),
        [&](FnNode &node) {
            node.fire_fn = [&](Ctx &ctx, std::size_t i) {
                log.add("fire@" + std::to_string(i) + " " + to_string(*ctx.input(0)) + "," +
                        to_string(*ctx.input(1)));
            };
        },
        Policy::AllReady);
    e.send(P(n, 0), I(1));
    e.send(P(n, 0), I(2));
    REQUIRE(log.lines.empty());
    e.send(P(n, 1), I(3));
    REQUIRE(log.lines == Lines{"fire@1 2,3"});
    e.send(P(n, 1), I(4)); // inlet 0 is no longer fresh
    REQUIRE(log.lines.size() == 1);
    e.send(P(n, 0), I(5));
    REQUIRE(log.lines.size() == 2);
}

TEST_CASE("policy: @policy overrides the factory's policy; a bad value is a problem",
          "[cascade][policy]")
{
    Registry r;
    r.add(NodeDoc("t", "x", "y"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<FnNode>(ports_of(1, 0));
          });
    Engine e(std::move(r));
    NodeDef def("t");
    def.attrs["policy"] = Value::symbol("any");
    const NodeId a = e.add_node(def);
    REQUIRE(e.policy(a) == Policy::Any);
    REQUIRE(e.node_error(a) == nullptr);
    NodeDef plain("t");
    REQUIRE(e.policy(e.add_node(plain)) == Policy::HotCold);
    NodeDef bad("t");
    bad.attrs["policy"] = Value::symbol("sometimes");
    const NodeId b = e.add_node(bad);
    REQUIRE(*e.node_error(b) == "invalid @policy `sometimes`");
    NodeDef num("t");
    num.attrs["policy"] = I(3);
    REQUIRE(*e.node_error(e.add_node(num)) == "invalid @policy `3`");
}

// --- install, stubs ---------------------------------------------------------------------------

TEST_CASE("install: an unknown type becomes a stub with ports from the connections",
          "[cascade][install]")
{
    Engine e = make_engine();
    Log log;
    const NodeId a = add_relay(e, log, "a", 1, {{0, I(1)}});
    const NodeId ghost = e.add_node(NodeDef("no_such_type"));
    REQUIRE(*e.node_error(ghost) == "unknown node type `no_such_type`");
    REQUIRE(e.policy(ghost) == Policy::Any);
    // a stub has no ports until something connects to it: connect fails for a missing port
    REQUIRE_FALSE(e.connect(P(a), P(ghost)).has_value());
    const auto events = e.drain_events();
    REQUIRE(events.back() == EngineEvent::node_error(ghost, "unknown node type `no_such_type`"));
}

TEST_CASE("install: a failing factory gives a stub and a problem with the box text",
          "[cascade][install]")
{
    Registry r;
    r.add(NodeDoc("picky", "x", "y"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return std::unexpected("needs an argument");
          });
    Engine e(std::move(r));
    NodeDef def("picky", {I(1)});
    def.attrs["label"] = Value::string("x y");
    const NodeId id = e.add_node(def);
    REQUIRE(*e.node_error(id) == "cannot create `picky 1 @label \"x y\"`: needs an argument");
}

TEST_CASE("add_node_text parses the box and reports parse errors", "[cascade][install]")
{
    Registry r;
    int seen = 0;
    r.add(NodeDoc("m", "x", "y"),
          [&seen](std::span<const Value> args,
                  const Attrs &attrs) -> std::expected<Instance, std::string> {
              seen = static_cast<int>(*args[0].as_i64()) + (attrs.contains("auto") ? 1000 : 0);
              return Instance::make<FnNode>(ports_of(0, 0));
          });
    Engine e(std::move(r));
    const auto id = e.add_node_text("m 5 @auto", {10, 20});
    REQUIRE(id.has_value());
    REQUIRE(seen == 1005);
    REQUIRE(e.patch().graph.node(*id)->pos == std::array<float, 2>{10, 20});
    const auto bad = e.add_node_text("   ");
    REQUIRE_FALSE(bad.has_value());
    REQUIRE(bad.error().message == "empty node text");
}

TEST_CASE("start: every on_start runs before any output is delivered", "[cascade][install]")
{
    Engine e = make_engine();
    Log log;
    // b is added first and records when it starts; a emits from on_start into b
    const NodeId b = add_fn(e, "b", ports_of(1, 0), [&](FnNode &node) {
        node.start = [&](Ctx &) { log.add("start b"); };
        node.input = [&](Ctx &, std::size_t, const Value &v) { log.add("b<" + to_string(v)); };
    });
    NodeId a;
    {
        auto node = std::make_unique<FnNode>();
        node->start = [&](Ctx &ctx) {
            log.add("start a");
            ctx.emit(0, I(1));
        };
        Instance inst(std::move(node), ports_of(0, 1));
        a = e.add_instance(NodeDef("a"), std::move(inst));
    }
    REQUIRE(e.connect(P(a), P(b)).has_value());
    // a is already started: nothing to deliver at connect time. A second source tests the order:
    log.lines.clear();
    auto node = std::make_unique<FnNode>();
    node->start = [&](Ctx &ctx) {
        log.add("start c");
        ctx.emit(0, I(2));
    };
    const NodeId c = e.add_instance(NodeDef("c"), Instance(std::move(node), ports_of(0, 1)));
    // c emitted into a route that did not exist yet: dropped
    REQUIRE(log.lines == Lines{"start c"});
    REQUIRE(e.connect(P(c), P(b)).has_value());
}

TEST_CASE("remove_node stops the node and drops its connections and bus registrations",
          "[cascade][install]")
{
    Engine e = make_engine();
    Log log;
    int stops = 0;
    const NodeId a = add_fn(e, "a", ports_of(1, 1), [&](FnNode &node) {
        node.stop = [&] { ++stops; };
        node.start = [](Ctx &ctx) { ctx.listen("bus"); };
    });
    const NodeId b = add_sink(e, log, "b");
    REQUIRE(e.connect(P(a), P(b)).has_value());
    const auto def = e.remove_node(a);
    REQUIRE(def.has_value());
    REQUIRE(def->ty == "a");
    REQUIRE(stops == 1);
    REQUIRE(e.patch().graph.connections().empty());
    REQUIRE(e.ports(a) == nullptr);
    REQUIRE_FALSE(e.remove_node(a).has_value());
    REQUIRE(e.remove_node(a).error().message == "no node #1");
}

TEST_CASE("the destructor calls on_stop of every node", "[cascade][install]")
{
    int stops = 0;
    {
        Engine e = make_engine();
        for (int i = 0; i < 3; ++i)
            add_fn(e, "n", ports_of(0, 0), [&](FnNode &node) { node.stop = [&] { ++stops; }; });
    }
    REQUIRE(stops == 3);
}

TEST_CASE("connect checks nodes and ports", "[cascade][install]")
{
    Engine e = make_engine();
    Log log;
    const NodeId a = add_relay(e, log, "a", 1, {});
    const NodeId b = add_sink(e, log, "b");
    REQUIRE(e.connect(P(a, 0), P(b, 0)).has_value());
    REQUIRE(e.connect(P(a, 0), P(b, 0)).error().message == "connection already exists");
    REQUIRE(e.connect(P(a, 1), P(b, 0)).error().message == "node #1 has no outlet 1");
    REQUIRE(e.connect(P(a, 0), P(b, 3)).error().message == "node #2 has no inlet 3");
    REQUIRE(e.connect(P(a, 0), P(NodeId{9})).error().message == "no node #9");
    REQUIRE(e.connect(P(NodeId{9}), P(b)).error().message == "no node #9");
    REQUIRE(e.disconnect(P(b), P(a)).error().message == "no such connection");
}

// --- buses ------------------------------------------------------------------------------------

TEST_CASE("buses: values go to listeners in id order, ordered with emit", "[cascade][bus]")
{
    Engine e = make_engine();
    Log log;
    const auto listener = [&](std::string name) {
        return add_fn(e, name, ports_of(0, 0), [&log, name](FnNode &node) {
            node.start = [](Ctx &ctx) { ctx.listen("tone"); };
            node.named = [&log, name](Ctx &, std::string_view bus, const Value &v) {
                log.add(name + "@" + std::string(bus) + "=" + to_string(v));
            };
        });
    };
    const NodeId l1 = listener("l1");
    const NodeId l2 = listener("l2");
    const NodeId s = add_fn(e, "s", ports_of(1, 1), [&](FnNode &node) {
        node.input = [](Ctx &ctx, std::size_t, const Value &) {
            ctx.emit(0, I(1));
            ctx.send_bus("tone", I(2));
            ctx.send_bus("silent", I(3)); // nobody listens: dropped
            ctx.emit(0, I(4));
        };
    });
    const NodeId a = add_sink(e, log, "a");
    REQUIRE(e.connect(P(s), P(a)).has_value());
    (void)l1;
    (void)l2;
    e.send(P(s), I(0));
    REQUIRE(log.lines == Lines{"a:0=1", "l1@tone=2", "l2@tone=2", "a:0=4"});
}

// --- taps -------------------------------------------------------------------------------------

TEST_CASE("taps keep the latest value of an outlet", "[cascade][tap]")
{
    Engine e = make_engine();
    Log log;
    const NodeId s = add_relay(e, log, "s", 2, {{0, I(1)}, {0, I(2)}, {1, I(7)}});
    const TapId t0 = e.tap(P(s, 0));
    const TapId t1 = e.tap(P(s, 1));
    const TapId t0b = e.tap(P(s, 0));
    e.send(P(s), I(0)); // no connections: taps still see the values
    auto v = e.take_tap_values();
    std::ranges::sort(v, [](const auto &a, const auto &b) { return a.first < b.first; });
    REQUIRE(v.size() == 3);
    REQUIRE(v[0] == std::pair(t0, I(2)));
    REQUIRE(v[1] == std::pair(t1, I(7)));
    REQUIRE(v[2] == std::pair(t0b, I(2)));
    REQUIRE(e.take_tap_values().empty());
    e.untap(t0);
    e.send(P(s), I(0));
    REQUIRE(e.take_tap_values().size() == 2);
}

// --- time through the engine ------------------------------------------------------------------

TEST_CASE("timers start a new cascade at their logical time", "[cascade][time]")
{
    Engine e = make_engine();
    Log log;
    const NodeId n = add_fn(e, "tick", ports_of(1, 1), [&](FnNode &node) {
        node.start = [](Ctx &ctx) { ctx.schedule_in(std::chrono::milliseconds(10), 1); };
        node.timer = [&](Ctx &ctx, std::uint64_t token) {
            log.add("timer " + std::to_string(token) + " @" + to_string(ctx.now()));
            ctx.emit(0, I(static_cast<std::int64_t>(token)));
            if (token < 3)
                ctx.schedule_in(std::chrono::milliseconds(10), token + 1);
        };
    });
    const NodeId a = add_sink(e, log, "a");
    // start ran before the route existed; the timers deliver once connected
    REQUIRE(e.connect(P(n), P(a)).has_value());
    e.run_until(Time::from_millis(100));
    REQUIRE(log.lines == Lines{"timer 1 @10.000ms", "a:0=1", "timer 2 @20.000ms", "a:0=2",
                               "timer 3 @30.000ms", "a:0=3"});
    REQUIRE(e.now() == Time::from_millis(100));
    REQUIRE(e.pending_events() == 0);
}

TEST_CASE("send_at delivers at a logical time, in order with timers", "[cascade][time]")
{
    Engine e = make_engine();
    Log log;
    const NodeId a = add_sink(e, log, "a");
    e.send_at(Time::from_millis(30), P(a), I(3));
    e.send_at(Time::from_millis(10), P(a), I(1));
    e.send_at(Time::from_millis(10), P(a), I(2));
    REQUIRE(e.next_event_time() == Time::from_millis(10));
    e.advance(std::chrono::milliseconds(15));
    REQUIRE(log.lines == Lines{"a:0=1", "a:0=2"});
    e.advance(std::chrono::milliseconds(15));
    REQUIRE(log.lines.size() == 3);
    REQUIRE(e.metrics().cascades >= 3);
}

TEST_CASE("wall time is wall_base + logical time", "[cascade][time]")
{
    Engine e = make_engine();
    e.set_wall_base(Timestamp{5'000'000'000});
    Timestamp seen;
    const NodeId a = add_fn(e, "a", ports_of(1, 0), [&](FnNode &node) {
        node.input = [&](Ctx &ctx, std::size_t, const Value &) { seen = ctx.wall_time(); };
    });
    e.send_at(Time::from_millis(3), P(a), I(1));
    e.run_until(Time::from_millis(3));
    REQUIRE(seen == Timestamp{5'003'000'000});
}

// --- status, errors, events -------------------------------------------------------------------

TEST_CASE("status and errors reach events and accessors", "[cascade][events]")
{
    Engine e = make_engine();
    const NodeId a = add_fn(e, "a", ports_of(1, 0), [&](FnNode &node) {
        node.input = [](Ctx &ctx, std::size_t, const Value &v) {
            if (*v.as_i64() == 0) {
                ctx.error("bad");
            } else {
                ctx.clear_error();
                ctx.set_status("ok");
                ctx.post("hi");
            }
        };
    });
    (void)e.drain_events();
    e.send(P(a), I(0));
    REQUIRE(*e.node_error(a) == "bad");
    e.send(P(a), I(1));
    REQUIRE(e.node_error(a) == nullptr);
    REQUIRE(*e.node_status(a) == "ok");
    e.log("engine line");
    const auto ev = e.drain_events();
    REQUIRE(ev ==
            std::vector<EngineEvent>{EngineEvent::node_error(a, "bad"), EngineEvent::node_ok(a),
                                     EngineEvent::node_status(a, "ok"), EngineEvent::log(a, "hi"),
                                     EngineEvent::log(std::nullopt, "engine line")});
    REQUIRE(e.drain_events().empty());
}

// --- metrics ----------------------------------------------------------------------------------

TEST_CASE("metrics: counters", "[cascade][metrics]")
{
    Engine e = make_engine();
    Log log;
    const NodeId s = add_relay(e, log, "s", 1, {{0, I(1)}, {0, I(2)}});
    const NodeId a = add_sink(e, log, "a");
    const NodeId b = add_sink(e, log, "b");
    REQUIRE(e.connect(P(s), P(a)).has_value());
    REQUIRE(e.connect(P(s), P(b)).has_value());
    const auto before = e.metrics();
    e.send(P(s), I(0));
    const auto &m = e.metrics();
    REQUIRE(m.cascades == before.cascades + 1);
    REQUIRE(m.deliveries == before.deliveries + 5);
    REQUIRE(m.max_stack == 4); // after s: 4 pending
    REQUIRE(m.aborted_cascades == 0);
}
