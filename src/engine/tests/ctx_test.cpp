#include <chrono>
#include <stdexcept>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/engine/node.hpp"

using namespace hy;
using namespace std::chrono;

namespace {

Value I(std::int64_t i)
{
    return Value::from(i);
}

/// The state a Ctx works on, owned by the test (the engine owns it in real life).
struct Fixture
{
    NodeId id{5};
    std::uint32_t generation = 3;
    Ports ports;
    Policy policy = Policy::HotCold;
    Inputs inputs;
    std::vector<Emit> out;
    Scheduler sched{ClockMode::Virtual};
    std::vector<EngineEvent> events;
    std::optional<std::string> error;
    std::optional<std::string> status;
    std::set<NodeId> ui_dirty;
    Buses buses;
    std::unordered_map<std::string, Value> vars;

    explicit Fixture(
        Ports p = Ports().hot("a", PortType::Any).cold("b", PortType::Any).cold("c", PortType::Any),
        Policy pol = Policy::HotCold)
        : ports(std::move(p))
        , policy(pol)
        , inputs(ports.inlets.size())
    {}

    CtxParts parts()
    {
        return CtxParts{id,     generation, inputs, ports,    policy, out, sched,
                        events, error,      status, ui_dirty, buses,  vars};
    }
};

} // namespace

TEST_CASE("ctx: identity and time", "[ctx]")
{
    Fixture f;
    f.sched.set_wall_base(Timestamp{1'000'000'000});
    f.sched.advance_to(Time::from_millis(2));
    Ctx ctx(f.parts());
    REQUIRE(ctx.node_id() == NodeId{5});
    REQUIRE(ctx.now() == Time::from_millis(2));
    REQUIRE(ctx.wall_time() == Timestamp{1'002'000'000});
    REQUIRE(ctx.ports().inlets.size() == 3);
}

TEST_CASE("ctx: input slots", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    REQUIRE(ctx.input(0) == nullptr);
    REQUIRE_FALSE(ctx.input_f64(0).has_value());
    ctx.set_input(1, I(7));
    REQUIRE(*ctx.input(1) == I(7));
    REQUIRE(ctx.input_f64(1) == 7.0);
    ctx.set_input(2, Value::symbol("x"));
    REQUIRE_FALSE(ctx.input_f64(2).has_value());
    // out of range: nothing happens
    ctx.set_input(9, I(1));
    REQUIRE(ctx.input(9) == nullptr);
    // set_input does not make the slot fresh
    REQUIRE_FALSE(f.inputs.fresh[1]);
}

TEST_CASE("ctx: accept under HotCold", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    REQUIRE(ctx.accept(0, I(1)));       // hot
    REQUIRE_FALSE(ctx.accept(1, I(2))); // cold: stored only
    REQUIRE(*ctx.input(1) == I(2));
    REQUIRE_FALSE(ctx.accept(5, I(3))); // no such inlet
    REQUIRE(f.inputs.fresh[0]);
    REQUIRE(f.inputs.fresh[1]);
}

TEST_CASE("ctx: accept under Any", "[ctx]")
{
    Fixture f(Ports().cold("a", PortType::Any).cold("b", PortType::Any), Policy::Any);
    Ctx ctx(f.parts());
    REQUIRE(ctx.accept(0, I(1)));
    REQUIRE(ctx.accept(1, I(2)));
    REQUIRE_FALSE(ctx.accept(2, I(3)));
}

TEST_CASE("ctx: accept under AllReady", "[ctx]")
{
    Fixture f(Ports().hot("a", PortType::Any).hot("b", PortType::Any).hot("c", PortType::Any),
              Policy::AllReady);
    Ctx ctx(f.parts());
    REQUIRE_FALSE(ctx.accept(0, I(1)));
    REQUIRE_FALSE(ctx.accept(0, I(2))); // the same inlet again: still waiting
    REQUIRE_FALSE(ctx.accept(1, I(3)));
    REQUIRE(ctx.accept(2, I(4)));                                      // everyone is fresh
    REQUIRE(f.inputs.fresh == std::vector<bool>{false, false, false}); // and reset
    REQUIRE(*ctx.input(0) == I(2));                                    // the values stay
    REQUIRE_FALSE(ctx.accept(1, I(5)));                                // a new round starts
    REQUIRE_FALSE(ctx.accept(0, I(6)));
    REQUIRE(ctx.accept(2, I(7)));
}

TEST_CASE("ctx: a node with no inlets accepts nothing", "[ctx]")
{
    Fixture f(Ports{});
    Ctx ctx(f.parts());
    REQUIRE_FALSE(ctx.accept(0, I(1)));
    f.policy = Policy::AllReady;
    REQUIRE_FALSE(ctx.accept(0, I(1))); // all_of over nothing must not fire
}

TEST_CASE("ctx: emit and send_bus keep call order", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    ctx.emit(1, I(1));
    ctx.send_bus("tone", I(2));
    ctx.emit(0, I(3));
    REQUIRE(f.out.size() == 3);
    REQUIRE(f.out[0].kind == Emit::Kind::Out);
    REQUIRE(f.out[0].outlet == 1);
    REQUIRE(f.out[1].kind == Emit::Kind::Bus);
    REQUIRE(f.out[1].bus == "tone");
    REQUIRE(f.out[1].value == I(2));
    REQUIRE(f.out[2].outlet == 0);
    // ctx.emit does not validate the outlet: the engine decides what to do with a bad one
    ctx.emit(99, I(4));
    REQUIRE(f.out.size() == 4);
}

TEST_CASE("ctx: listen and unlisten", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    ctx.listen("a");
    ctx.listen("a"); // idempotent
    ctx.listen("b");
    REQUIRE(f.buses.at("a") == std::set<NodeId>{NodeId{5}});
    REQUIRE(f.buses.size() == 2);
    f.buses["a"].insert(NodeId{2}); // another node
    ctx.unlisten("a");
    REQUIRE(f.buses.at("a") == std::set<NodeId>{NodeId{2}});
    ctx.unlisten("b");
    REQUIRE_FALSE(f.buses.contains("b")); // an empty bus disappears
    ctx.unlisten("nope");                 // unknown: nothing happens
    REQUIRE(f.buses.size() == 1);
}

TEST_CASE("ctx: shared variables", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    REQUIRE(ctx.var("x") == nullptr);
    ctx.set_var("x", I(1));
    REQUIRE(*ctx.var("x") == I(1));
    ctx.set_var("x", I(2));
    REQUIRE(*ctx.var("x") == I(2));
    Fixture g;
    g.vars = f.vars; // the map is the engine's: another node sees the same values
    Ctx other(g.parts());
    REQUIRE(*other.var("x") == I(2));
}

TEST_CASE("ctx: timers carry the node, generation and token", "[ctx]")
{
    Fixture f;
    f.sched.advance_to(Time::from_millis(10));
    Ctx ctx(f.parts());
    const TimerId a = ctx.schedule_in(milliseconds(5), 11);
    const TimerId b = ctx.schedule_at(Time::from_millis(12), 22);
    ctx.schedule_at(Time::from_millis(1), 33); // the past: clamped to now
    ctx.cancel(b);
    REQUIRE(a != b);

    std::vector<std::pair<Time, std::uint64_t>> got;
    while (auto e = f.sched.pop_due(Time::max())) {
        const auto &t = std::get<TimerEvent>(e->event);
        REQUIRE(t.node == NodeId{5});
        REQUIRE(t.generation == 3);
        got.emplace_back(e->time, t.token);
    }
    REQUIRE(got == std::vector<std::pair<Time, std::uint64_t>>{{Time::from_millis(10), 33},
                                                               {Time::from_millis(15), 11}});
}

TEST_CASE("ctx: post, status and ui_changed", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    ctx.post("hello");
    REQUIRE(f.events == std::vector<EngineEvent>{EngineEvent::log(NodeId{5}, "hello")});
    f.events.clear();

    ctx.set_status("connected");
    ctx.set_status("connected"); // the same text: no event
    REQUIRE(f.events == std::vector<EngineEvent>{EngineEvent::node_status(NodeId{5}, "connected")});
    ctx.set_status("");
    ctx.set_status(""); // already clear
    REQUIRE(f.events.size() == 2);
    REQUIRE(f.events[1] == EngineEvent::node_status(NodeId{5}, std::nullopt));
    REQUIRE_FALSE(f.status.has_value());

    ctx.ui_changed();
    ctx.ui_changed();
    REQUIRE(f.ui_dirty == std::set<NodeId>{NodeId{5}});
}

TEST_CASE("ctx: an identical error in a row is reported once", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    ctx.error("bad input");
    ctx.error("bad input");
    REQUIRE(f.events == std::vector<EngineEvent>{EngineEvent::node_error(NodeId{5}, "bad input")});
    ctx.error("other");
    ctx.error("bad input"); // not "in a row" any more: reported again
    REQUIRE(f.events.size() == 3);
    REQUIRE(f.error == "bad input");
    ctx.clear_error();
    ctx.clear_error(); // nothing to clear
    REQUIRE(f.events.size() == 4);
    REQUIRE(f.events.back() == EngineEvent::node_ok(NodeId{5}));
    REQUIRE_FALSE(f.error.has_value());
    ctx.error("bad input"); // after a clear it is news again
    REQUIRE(f.events.size() == 5);
}

TEST_CASE("guarded_call: an exception becomes the node's error (T7)", "[ctx]")
{
    Fixture f;
    Ctx ctx(f.parts());
    REQUIRE(guarded_call(ctx, [&] { ctx.emit(0, I(1)); }));
    REQUIRE(f.events.empty());

    REQUIRE_FALSE(guarded_call(ctx, [] { throw std::runtime_error("boom"); }));
    REQUIRE(f.events == std::vector<EngineEvent>{EngineEvent::node_error(NodeId{5}, "boom")});

    REQUIRE_FALSE(guarded_call(ctx, [] { throw 42; }));
    REQUIRE(f.error == "unknown exception");

    // bad_alloc and std::out_of_range are std::exception too
    REQUIRE_FALSE(guarded_call(ctx, [] { (void)std::string("x").at(5); }));
    REQUIRE(f.error->find("basic_string") != std::string::npos);
    // the same text twice in a row is still reported once
    f.events.clear();
    REQUIRE_FALSE(guarded_call(ctx, [] { throw std::runtime_error("again"); }));
    REQUIRE_FALSE(guarded_call(ctx, [] { throw std::runtime_error("again"); }));
    REQUIRE(f.events.size() == 1);
}
