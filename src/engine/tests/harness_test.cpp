#include <thread>

#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"
#include "hy/engine/testing.hpp"

using namespace hy;
using namespace hy::test;
using hy::testing::Harness;
using Lines = std::vector<std::string>;

namespace {

/// `metro <ms>`: emits a bang every <ms> after start; `stop`/`start` on inlet 0. A miniature of the
/// real node, enough to port a node test onto the harness.
class MiniMetro final : public Node
{
public:
    explicit MiniMetro(double ms)
        : period_(millis(ms))
    {}
    void on_start(Ctx &ctx) override { ctx.schedule_in(period_, 0); }
    void on_timer(Ctx &ctx, std::uint64_t) override
    {
        ctx.emit(0, Value::bang());
        ctx.post("tick");
        ctx.schedule_in(period_, 0);
    }

private:
    std::chrono::nanoseconds period_;
};

Registry harness_registry()
{
    Registry r;
    r.add(NodeDoc("metro", "time", "d"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              if (args.empty())
                  return std::unexpected("metro needs a period");
              return Instance::make<MiniMetro>(ports_of(1, 1), args[0].as_f64().value_or(0));
          });
    r.add(NodeDoc("double", "math", "d"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              auto n = std::make_unique<FnNode>();
              n->input = [](Ctx &ctx, std::size_t, const Value &v) {
                  if (const auto x = v.as_f64())
                      ctx.emit(0, Value::from(*x * 2));
                  else
                      ctx.error("not a number");
              };
              return Instance(std::move(n), ports_of(1, 1));
          });
    return r;
}

} // namespace

TEST_CASE("harness: a node test in the style the nodes are ported in", "[harness]")
{
    Harness h(harness_registry());
    const NodeId dbl = h.add("double");
    const hy::testing::Probe out = h.probe(dbl, 0);
    h.send(dbl, 0, Value::from(21));
    h.send(dbl, 0, Value::from(0.5));
    REQUIRE(out.values() == std::vector<Value>{Value::from(42.0), Value::from(1.0)});
    REQUIRE(out.len() == 2);
    REQUIRE_FALSE(out.is_empty());
    REQUIRE(out.take().size() == 2);
    REQUIRE(out.is_empty());
    h.send(dbl, 0, Value::symbol("x"));
    REQUIRE(*h.error(dbl) == "not a number");
    REQUIRE(out.is_empty());
}

TEST_CASE("harness: virtual time, probes record arrival times", "[harness]")
{
    Harness h(harness_registry());
    const NodeId m = h.add("metro 100");
    const auto probe = h.probe(m, 0);
    h.advance_ms(250);
    REQUIRE(probe.len() == 2);
    REQUIRE(probe.times_ms() == std::vector<double>{100.0, 200.0});
    h.advance_ms(50);
    REQUIRE(probe.len() == 3);
    REQUIRE(h.logs() == Lines{"tick", "tick", "tick"});
    REQUIRE(h.logs().empty()); // taken
}

TEST_CASE("harness: the journal orders arrivals across probes", "[harness]")
{
    Harness h(harness_registry());
    const NodeId a = h.add("double");
    const NodeId b = h.add("double");
    h.connect(a, 0, b, 0);
    const auto pa = h.probe(a, 0);
    const auto pb = h.probe_labeled(b, 0, "final");
    h.bang(a); // a bang is not a number: error, no output
    h.send(a, 0, Value::from(1));
    const auto j = h.journal();
    REQUIRE(j.size() == 2);
    // depth first: a's first connection (to b) is followed to the end before its probe is reached
    REQUIRE(j[0].first == "final");
    REQUIRE(j[0].second == Value::from(4.0));
    REQUIRE(j[1].first == "1:0");
    REQUIRE(j[1].second == Value::from(2.0));
    REQUIRE(h.journal().empty());
    REQUIRE(*h.error(a) == "not a number");
    REQUIRE_FALSE(h.error(b).has_value());
    REQUIRE(pa.len() == 1);
    REQUIRE(pb.len() == 1);
}

TEST_CASE("harness: errors in add and connect throw; unknown types become stubs", "[harness]")
{
    Harness h(harness_registry());
    REQUIRE_THROWS_WITH(h.add("   "), "cannot add `   `: empty node text");
    const NodeId stub = h.add("no_such");
    REQUIRE(*h.error(stub) == "unknown node type `no_such`");
    const NodeId bad = h.add("metro");
    REQUIRE(*h.error(bad) == "cannot create `metro`: metro needs a period");
    const NodeId d = h.add("double");
    REQUIRE_THROWS_WITH(h.connect(d, 3, d, 0),
                        "cannot connect #3:3 \xe2\x86\x92 #3:0: node #3 has no outlet 3");
    REQUIRE_THROWS(h.probe(d, 7));
    REQUIRE_FALSE(h.events().empty());
}

TEST_CASE("harness: the probe node is a hidden-by-name `__probe` of policy any", "[harness]")
{
    Harness h(harness_registry());
    const NodeId d = h.add("double");
    h.probe(d, 0);
    const NodeDef *probe = nullptr;
    for (const auto &[id, def] : h.engine.patch().graph.nodes())
        if (def.ty == "__probe")
            probe = &def;
    REQUIRE(probe != nullptr);
    REQUIRE(h.engine.policy(probe->id) == Policy::Any);
}

TEST_CASE("harness: probe and run_until on a real-time engine", "[harness][concurrency]")
{
    Engine e(harness_registry(), ClockMode::Real);
    const NodeId m = *e.add_node_text("metro 5");
    const auto p = hy::testing::probe(e, m, 0);
    const auto events =
        hy::testing::run_until(e, std::chrono::seconds(5), [&] { return p.len() >= 3; });
    REQUIRE(p.len() >= 3);
    REQUIRE(std::ranges::any_of(events, [](const EngineEvent &ev) {
        return ev.kind == EngineEvent::Kind::Log && ev.text == "tick";
    }));
    // times increase and are about 5 ms apart or more
    const auto t = p.times_ms();
    REQUIRE(t[0] >= 5.0);
    REQUIRE(t[1] > t[0]);
    // a timeout ends the run too
    Engine idle(harness_registry(), ClockMode::Real);
    const auto t0 = std::chrono::steady_clock::now();
    hy::testing::run_until(idle, std::chrono::milliseconds(50), [] { return false; });
    REQUIRE(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(2));
}
