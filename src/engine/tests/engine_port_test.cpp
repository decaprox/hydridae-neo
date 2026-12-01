// A port of rust:crates/hy-engine/tests/engine.rs: scheduler and live-editing tests with small
// purpose-built nodes. Names follow the Rust tests.
#include <atomic>
#include <thread>

#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"
#include "hy/engine/testing.hpp"

using namespace hy;
using namespace hy::test;
using hy::testing::Harness;
using namespace std::chrono;

namespace {

/// Forwards any input to outlet 0.
class Pass final : public Node
{
public:
    void fire(Ctx &ctx, std::size_t inlet) override
    {
        if (const Value *v = ctx.input(inlet))
            ctx.emit(0, *v);
    }
};

/// Emits bang on outlet 1, then on outlet 0 (like `trigger b b`).
class Seq2 final : public Node
{
public:
    void fire(Ctx &ctx, std::size_t) override
    {
        ctx.emit(1, Value::bang());
        ctx.emit(0, Value::bang());
    }
};

/// Hot left + cold right float inlets, emits the sum.
class Add final : public Node
{
public:
    void fire(Ctx &ctx, std::size_t) override
    {
        ctx.emit(0, Value::from(ctx.input_f64(0).value_or(0.0) + ctx.input_f64(1).value_or(0.0)));
    }
};

/// Emits a list of its two inputs.
class Join final : public Node
{
public:
    void fire(Ctx &ctx, std::size_t) override
    {
        ctx.emit(0, Value::list({*ctx.input(0), *ctx.input(1)}));
    }
};

/// Emits a counter every `period`, scheduled from the previous logical time (no drift).
class Tick final : public Node
{
public:
    explicit Tick(nanoseconds period)
        : period_(period)
    {}
    void on_start(Ctx &ctx) override
    {
        next_ = ctx.now() + period_;
        timer_ = ctx.schedule_at(next_, 0);
    }
    void on_timer(Ctx &ctx, std::uint64_t) override
    {
        ctx.emit(0, Value::from(++n_));
        next_ = next_ + period_;
        timer_ = ctx.schedule_at(next_, 0);
    }

private:
    nanoseconds period_;
    Time next_;
    std::int64_t n_ = 0;
    std::optional<TimerId> timer_;
};

/// Doubles its input asynchronously: the work runs on an IO task.
class Slow final : public Node
{
public:
    class Work final : public IoTask
    {
    public:
        explicit Work(double x)
            : x_(x)
        {}
        void start(NodeSender out) override
        {
            std::this_thread::sleep_for(milliseconds(5));
            out.send_value(x_ * 2.0);
        }
        void stop() override {}

    private:
        double x_;
    };
    void fire(Ctx &ctx, std::size_t) override
    {
        ctx.spawn(std::make_unique<Work>(ctx.input_f64(0).value_or(0.0)));
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const double *v = payload_cast<double>(msg))
            ctx.emit(0, Value::from(*v));
    }
};

/// `outs N`: N outlets; counts starts; handles `@gain` in place.
class Outs final : public Node
{
public:
    explicit Outs(std::atomic<int> *starts)
        : starts_(starts)
    {}
    void on_start(Ctx &) override { ++*starts_; }
    bool on_attr(Ctx &, std::string_view name, const Value &) override { return name == "gain"; }

private:
    std::atomic<int> *starts_;
};

Ports any_io()
{
    return Ports().hot("in", PortType::Any, "").outlet("out", PortType::Any, "");
}

Registry make_registry(std::atomic<int> *starts)
{
    Registry r;
    r.add(NodeDoc("pass", "test", ""),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Pass>(any_io()).with_policy(Policy::Any);
          });
    r.add(NodeDoc("seq2", "test", ""),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Seq2>(Ports()
                                              .hot("in", PortType::Any, "")
                                              .outlet("left", PortType::Bang, "")
                                              .outlet("right", PortType::Bang, ""));
          });
    r.add(NodeDoc("add", "test", ""),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Add>(Ports()
                                             .hot("a", PortType::Float, "")
                                             .cold("b", PortType::Float, "")
                                             .outlet("sum", PortType::Float, ""));
          });
    r.add(NodeDoc("join", "test", ""),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Join>(Ports()
                                              .hot("a", PortType::Any, "")
                                              .hot("b", PortType::Any, "")
                                              .outlet("out", PortType::List, ""))
                  .with_policy(Policy::AllReady);
          });
    r.add(NodeDoc("tick", "test", ""),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              const auto ms = args.empty() ? std::nullopt : args[0].as_f64();
              if (!ms)
                  return std::unexpected("period expected");
              return Instance::make<Tick>(Ports().outlet("n", PortType::Int, ""), millis(*ms));
          });
    r.add(NodeDoc("slow", "test", ""),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Slow>(any_io());
          });
    r.add(NodeDoc("outs", "test", ""),
          [starts](std::span<const Value> args,
                   const Attrs &) -> std::expected<Instance, std::string> {
              const std::int64_t n = args.empty() ? 1 : args[0].as_i64().value_or(1);
              Ports p = Ports().hot("in", PortType::Any, "");
              for (std::int64_t i = 0; i < n; ++i)
                  p = p.outlet("o" + std::to_string(i), PortType::Any, "");
              return Instance::make<Outs>(std::move(p), starts);
          });
    return r;
}

std::atomic<int> unused_starts{0};

std::vector<std::string> labels(const std::vector<std::pair<std::string, Value>> &j)
{
    std::vector<std::string> v;
    for (const auto &[l, x] : j)
        v.push_back(l);
    return v;
}

using Labels = std::vector<std::string>;

} // namespace

TEST_CASE("depth_first_order_and_explicit_fan_out_order", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId s = h.add("seq2");
    const NodeId a = h.add("pass");
    h.connect(s, 1, a, 0);      // right outlet, first connection
    h.probe_labeled(s, 1, "b"); // right outlet, second connection
    h.probe_labeled(a, 0, "a");
    h.probe_labeled(s, 0, "c"); // left outlet
    h.bang(s);
    // Right outlet first (emit order), its first connection's whole subtree before the second.
    REQUIRE(labels(h.journal()) == Labels{"a", "b", "c"});

    const PortRef probe_b = h.engine.patch().graph.outgoing(P(s, 1))[1].to;
    REQUIRE(h.engine.reorder(P(s, 1), probe_b, 0).has_value());
    h.bang(s);
    REQUIRE(labels(h.journal()) == Labels{"b", "a", "c"});
}

TEST_CASE("hot_and_cold_inlets", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId add = h.add("add");
    const auto out = h.probe(add, 0);
    h.send(add, 1, F(5.0));
    REQUIRE(out.values().empty()); // cold inlet must not fire
    h.send(add, 0, F(1.0));
    h.send(add, 0, F(2.0));
    REQUIRE(out.take() == std::vector<Value>{F(6.0), F(7.0)});
}

TEST_CASE("implicit_conversion_and_type_errors", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId add = h.add("add");
    const auto out = h.probe(add, 0);
    h.send(add, 0, I(2));
    REQUIRE(out.take() == std::vector<Value>{F(2.0)});
    h.send(add, 0, Value::symbol("oops"));
    REQUIRE(out.take().empty());
    REQUIRE(h.error(add)->find("expects float, got symbol") != std::string::npos);
}

TEST_CASE("all_ready_policy_waits_for_every_inlet", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId j = h.add("join");
    const auto out = h.probe(j, 0);
    h.send(j, 0, I(1));
    h.send(j, 0, I(2));
    REQUIRE(out.values().empty());
    h.send(j, 1, I(3));
    REQUIRE(out.take() == std::vector<Value>{Value::list({I(2), I(3)})});
    h.send(j, 1, I(4));
    REQUIRE(out.values().empty()); // freshness is reset after firing
}

TEST_CASE("policy_override_by_attribute", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId add = h.add("add @policy any");
    REQUIRE(h.engine.policy(add) == Policy::Any);
    const auto out = h.probe(add, 0);
    h.send(add, 1, F(5.0));
    REQUIRE(out.take() == std::vector<Value>{F(5.0)});
    REQUIRE(h.engine.set_attr(add, "policy", Value::symbol("hot_cold")).has_value());
    h.send(add, 1, F(1.0));
    REQUIRE(out.take().empty());
}

TEST_CASE("feedback_loop_is_aborted", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId p = h.add("pass");
    h.connect(p, 0, p, 0);
    h.send(p, 0, Value::bang());
    REQUIRE(h.engine.metrics().aborted_cascades == 1);
    REQUIRE(h.error(p)->find("feedback loop") != std::string::npos);
}

TEST_CASE("timers_follow_logical_time_without_drift", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId t = h.add("tick 100");
    const auto out = h.probe(t, 0);
    h.advance_ms(350);
    REQUIRE(out.times_ms() == std::vector<double>{100.0, 200.0, 300.0});
    h.advance_ms(50);
    REQUIRE(out.times_ms().size() == 4);
    REQUIRE(h.engine.now() == Time::from_millis(400));
}

TEST_CASE("removing_a_node_cancels_its_timers", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId t = h.add("tick 10");
    const auto out = h.probe(t, 0);
    h.advance_ms(25);
    REQUIRE(out.take().size() == 2);
    REQUIRE(h.engine.remove_node(t).has_value());
    h.advance_ms(100);
    REQUIRE(out.values().empty());
}

TEST_CASE("unknown_types_become_stubs_and_keep_their_data", "[port]")
{
    const char *src = R"({
  "format": "hydridae.patch", "version": 1,
  "nodes": [
    { "id": 1, "type": "no-such-node", "args": [1, "x"], "attrs": { "k": 2 }, "pos": [0, 0] },
    { "id": 2, "type": "pass", "pos": [0, 0] }
  ],
  "connections": [ { "from": [1, 2], "to": [2, 0], "order": 0 } ]
})";
    auto patch = Patch::from_json_str(src);
    REQUIRE(patch.has_value());
    Engine e(make_registry(&unused_starts), ClockMode::Virtual);
    const LoadReport report = e.load(std::move(*patch));
    REQUIRE(report.problems.size() == 1);
    REQUIRE(e.node_error(NodeId{1})->find("unknown node type") != std::string::npos);
    REQUIRE(e.ports(NodeId{1})->outlets.size() == 3); // ports inferred from connections
    REQUIRE(e.patch().graph.connections().size() == 1);
    const std::string saved = *e.patch().to_json_string();
    REQUIRE(saved.find("no-such-node") != std::string::npos);
    REQUIRE(saved.find("\"k\": 2") != std::string::npos);
}

TEST_CASE("invalid_connections_are_dropped_on_load", "[port]")
{
    const char *src = R"({
  "format": "hydridae.patch", "version": 1,
  "nodes": [
    { "id": 1, "type": "pass", "pos": [0, 0] },
    { "id": 2, "type": "pass", "pos": [0, 0] }
  ],
  "connections": [ { "from": [1, 5], "to": [2, 0], "order": 0 } ]
})";
    Engine e(make_registry(&unused_starts), ClockMode::Virtual);
    const LoadReport report = e.load(std::move(*Patch::from_json_str(src)));
    REQUIRE(report.problems.size() == 1);
    REQUIRE(e.patch().graph.connections().empty());
}

TEST_CASE("set_args_recreates_and_drops_misfit_connections", "[port]")
{
    std::atomic<int> starts{0};
    Harness h(make_registry(&starts));
    const NodeId o = h.add("outs 3");
    const NodeId p = h.add("pass");
    h.connect(o, 2, p, 0);
    h.connect(o, 0, p, 0);
    REQUIRE(starts == 1);
    const auto dropped = h.engine.set_args(o, {I(1)});
    REQUIRE(dropped.has_value());
    REQUIRE(dropped->size() == 1);
    REQUIRE(dropped->front().from.port == 2);
    REQUIRE(starts == 2);
    // in-place attribute does not recreate, unknown one does
    REQUIRE(h.engine.set_attr(o, "gain", F(0.5)).has_value());
    REQUIRE(starts == 2);
    REQUIRE(h.engine.set_attr(o, "other", I(1)).has_value());
    REQUIRE(starts == 3);
}

TEST_CASE("engine_handle_calls_run_on_the_scheduler", "[port][concurrency]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId p = h.add("pass");
    const auto out = h.probe(p, 0);
    const EngineHandle handle = h.engine.handle();
    std::thread([&] {
        handle.send(P(p), I(1));
        handle.call([p](Engine &e) { e.send(P(p), I(2)); });
    }).join();
    h.advance_ms(0);
    REQUIRE(out.take() == std::vector<Value>{I(1), I(2)});
}

namespace {

void run_realtime_for(Engine &e, milliseconds d, const std::function<void()> &meanwhile = {})
{
    std::atomic<bool> stop{false};
    std::thread t([&] {
        std::this_thread::sleep_for(d);
        stop = true;
        e.handle().call([](Engine &) {}); // wake the loop
    });
    std::thread helper;
    if (meanwhile)
        helper = std::thread(meanwhile);
    e.run_realtime(stop, [](std::vector<EngineEvent>) {});
    t.join();
    if (helper.joinable())
        helper.join();
}

} // namespace

TEST_CASE("async_tasks_report_back_as_events", "[port][concurrency]")
{
    ManualIoRuntime rt;
    Engine e(make_registry(&unused_starts), ClockMode::Real);
    e.set_runtime(&rt);
    const NodeId slow = *e.add_node_text("slow");
    std::mutex m;
    std::vector<Value> values;
    auto sink = std::make_unique<FnNode>();
    sink->input = [&](Ctx &, std::size_t, const Value &v) {
        std::lock_guard lock(m);
        values.push_back(v);
    };
    const NodeId sink_id = e.add_instance(
        NodeDef("sink"), Instance(std::move(sink), Ports().hot("in", PortType::Any, "")));
    REQUIRE(e.connect(P(slow), P(sink_id)).has_value());
    e.send(P(slow), F(21.0));
    // the "IO thread" is this helper: it runs the task, which sleeps 5 ms and sends the result
    run_realtime_for(e, milliseconds(200), [&] {
        std::this_thread::sleep_for(milliseconds(20));
        rt.step();
    });
    std::lock_guard lock(m);
    REQUIRE(values == std::vector<Value>{F(42.0)});
}

TEST_CASE("realtime_mode_records_lateness", "[port][concurrency]")
{
    Engine e(make_registry(&unused_starts), ClockMode::Real);
    REQUIRE(e.add_node_text("tick 5").has_value());
    run_realtime_for(e, milliseconds(100));
    const Jitter &j = e.metrics().lateness;
    INFO("ticks " << j.count);
    REQUIRE(j.count >= 10);
    REQUIRE(j.max < milliseconds(50));
}

TEST_CASE("apply_graph_keeps_untouched_nodes_running", "[port]")
{
    std::atomic<int> starts{0};
    Harness h(make_registry(&starts));
    const NodeId keep = h.add("outs 2");
    const NodeId change = h.add("outs 1");
    const NodeId gone = h.add("pass");
    h.connect(keep, 1, change, 0);
    h.connect(keep, 0, gone, 0);
    REQUIRE(starts == 2);
    const Graph before = h.engine.patch().graph;

    Graph target = before;
    REQUIRE(target.remove_node(gone).has_value());
    target.node_mut(change)->args = {I(3)};
    target.node_mut(keep)->pos = {10.0f, 20.0f};
    const NodeId added = target.add_node(NodeDef("pass"));
    REQUIRE(target.connect(P(change, 2), P(added)).has_value());
    REQUIRE(h.engine.apply_graph(target).empty());
    // only `change` was recreated (a third start); `keep` kept running
    REQUIRE(starts == 3);
    REQUIRE(h.engine.patch().graph.node(keep)->pos == std::array<float, 2>{10.0f, 20.0f});
    REQUIRE(h.engine.ports(change)->outlets.size() == 3);
    REQUIRE(h.engine.ports(gone) == nullptr);
    REQUIRE(h.engine.patch().graph.connections().size() == 2);

    // and back (undo)
    h.engine.apply_graph(before);
    REQUIRE(h.engine.patch().graph.nodes() == before.nodes());
    REQUIRE(h.engine.patch().graph.sorted_connections() == before.sorted_connections());
    REQUIRE(h.engine.ports(added) == nullptr);
}

TEST_CASE("taps_observe_latest_outlet_value", "[port]")
{
    Harness h(make_registry(&unused_starts));
    const NodeId p = h.add("pass");
    const TapId tap = h.engine.tap(P(p));
    for (int i = 0; i < 5; ++i)
        h.send(p, 0, I(i));
    REQUIRE(h.engine.take_tap_values() == std::vector<std::pair<TapId, Value>>{{tap, I(4)}});
    REQUIRE(h.engine.take_tap_values().empty());
    h.engine.untap(tap);
    h.send(p, 0, I(9));
    REQUIRE(h.engine.take_tap_values().empty());
}

TEST_CASE("nodes_start_before_receiving_data_on_load", "[port]")
{
    // a node emitting from on_start must not reach a node that has not started yet
    std::vector<bool> log;
    Registry r;
    r.add(NodeDoc("starter", "t", ""),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              auto n = std::make_unique<FnNode>();
              n->start = [](Ctx &ctx) { ctx.emit(0, Value::bang()); };
              return Instance(std::move(n), Ports().outlet("o", PortType::Any, ""));
          });
    r.add(NodeDoc("needs", "t", ""),
          [&log](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              auto started = std::make_shared<bool>(false);
              auto n = std::make_unique<FnNode>();
              n->start = [started](Ctx &) { *started = true; };
              n->input = [started, &log](Ctx &, std::size_t, const Value &) {
                  log.push_back(*started);
              };
              return Instance(std::move(n), Ports().hot("i", PortType::Any, ""));
          });
    const char *src = R"({"format": "hydridae.patch", "version": 1,
      "nodes": [{"id": 1, "type": "starter", "pos": [0, 0]}, {"id": 2, "type": "needs", "pos": [0, 0]}],
      "connections": [{"from": [1, 0], "to": [2, 0], "order": 0}]})";
    Engine e(std::move(r), ClockMode::Virtual);
    e.load(std::move(*Patch::from_json_str(src)));
    REQUIRE(log == std::vector<bool>{true});
}
