#include <atomic>
#include <thread>

#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"

using namespace hy;
using namespace hy::test;
using namespace std::chrono;
using Lines = std::vector<std::string>;

namespace {

struct Num final : AsyncPayload
{
    explicit Num(int x)
        : v(x)
    {}
    int v;
};

/// A node that remembers its sender and logs what arrives through on_async.
struct AsyncNode final : Node
{
    NodeSender *out_sender;
    Log *log;
    std::string name;
    AsyncNode(NodeSender *s, Log *l, std::string n)
        : out_sender(s)
        , log(l)
        , name(std::move(n))
    {}
    void on_start(Ctx &ctx) override { *out_sender = ctx.sender(); }
    void on_async(Ctx &ctx, AsyncMsg m) override
    {
        const auto *n = dynamic_cast<Num *>(m.get());
        log->add(name + " async " + std::to_string(n ? n->v : -1));
        if (n)
            ctx.emit(0, Value::from(n->v));
    }
};

NodeId add_async(Engine &e, Log &log, NodeSender &sender, std::string name = "a")
{
    return e.add_instance(NodeDef(name),
                          Instance::make<AsyncNode>(ports_of(0, 1), &sender, &log, name));
}

} // namespace

// --- Inbox ------------------------------------------------------------------------------------

TEST_CASE("inbox: FIFO, close drops and refuses, wait_pop times out", "[inbox]")
{
    Inbox in;
    InboxMsg m;
    REQUIRE_FALSE(in.try_pop(m));
    REQUIRE(in.push(SendInbox{PortRef{NodeId{1}, 0}, I(1)}));
    REQUIRE(in.push(SendInbox{PortRef{NodeId{1}, 0}, I(2)}));
    REQUIRE(in.size() == 2);
    REQUIRE(in.try_pop(m));
    REQUIRE(std::get<SendInbox>(m).value == I(1));
    const auto t0 = steady_clock::now();
    REQUIRE(in.wait_pop(seconds(1), m)); // already there: no wait
    REQUIRE(std::get<SendInbox>(m).value == I(2));
    REQUIRE(steady_clock::now() - t0 < milliseconds(500));
    REQUIRE_FALSE(in.wait_pop(milliseconds(5), m));
    in.push(SendInbox{PortRef{}, I(3)});
    in.close();
    REQUIRE(in.closed());
    REQUIRE(in.size() == 0);
    REQUIRE_FALSE(in.push(SendInbox{PortRef{}, I(4)}));
    REQUIRE_FALSE(in.wait_pop(seconds(1), m)); // closed and empty: returns at once
}

TEST_CASE("inbox: wait_pop wakes on a push from another thread", "[inbox][concurrency]")
{
    Inbox in;
    std::jthread t([&] {
        std::this_thread::sleep_for(milliseconds(20));
        in.push(SendInbox{PortRef{}, I(7)});
    });
    InboxMsg m;
    const auto t0 = steady_clock::now();
    REQUIRE(in.wait_pop(seconds(5), m));
    REQUIRE(steady_clock::now() - t0 < seconds(2));
}

// --- timers -----------------------------------------------------------------------------------

TEST_CASE("timers: schedule_at, schedule_in, cancel", "[timers]")
{
    Engine e(Registry{});
    Log log;
    TimerId to_cancel;
    const NodeId n = add_fn(e, "n", ports_of(1, 0), [&](FnNode &node) {
        node.input = [&](Ctx &ctx, std::size_t, const Value &) {
            ctx.schedule_in(milliseconds(5), 1);
            to_cancel = ctx.schedule_at(Time::from_millis(8), 2);
            ctx.schedule_at(Time::from_millis(1), 3); // the past: now
        };
        node.timer = [&](Ctx &ctx, std::uint64_t t) {
            log.add("t" + std::to_string(t) + "@" + to_string(ctx.now()));
            if (t == 1)
                ctx.cancel(to_cancel);
        };
    });
    e.send_at(Time::from_millis(2), P(n), I(0));
    e.run_until(Time::from_millis(20));
    // the input arrives at 2 ms: t3 at 2 ms (clamped), t1 at 7 ms cancels t2 (8 ms)
    REQUIRE(log.lines == Lines{"t3@2.000ms", "t1@7.000ms"});
}

TEST_CASE("timers: a recreated node does not receive the old timers (generation)", "[timers]")
{
    Engine e(Registry{});
    Log log;
    const NodeId n = add_fn(e, "old", ports_of(0, 0), [&](FnNode &node) {
        node.start = [](Ctx &ctx) { ctx.schedule_in(milliseconds(10), 1); };
        node.timer = [&](Ctx &, std::uint64_t) { log.add("old timer"); };
    });
    auto fresh = std::make_unique<FnNode>();
    fresh->start = [](Ctx &ctx) { ctx.schedule_in(milliseconds(10), 2); };
    fresh->timer = [&](Ctx &, std::uint64_t t) { log.add("new timer " + std::to_string(t)); };
    REQUIRE(e.replace_instance(n, Instance(std::move(fresh), ports_of(0, 0))));
    REQUIRE_FALSE(e.replace_instance(NodeId{99}, Instance::make<Proxy>(ports_of(0, 0))));
    e.run_until(Time::from_millis(50));
    REQUIRE(log.lines == Lines{"new timer 2"});
}

TEST_CASE("timers: a removed node's timers are dropped", "[timers]")
{
    Engine e(Registry{});
    Log log;
    const NodeId n = add_fn(e, "n", ports_of(0, 0), [&](FnNode &node) {
        node.start = [](Ctx &ctx) { ctx.schedule_in(milliseconds(10), 1); };
        node.timer = [&](Ctx &, std::uint64_t) { log.add("timer"); };
    });
    REQUIRE(e.remove_node(n).has_value());
    e.run_until(Time::from_millis(50));
    REQUIRE(log.lines.empty());
    REQUIRE(e.drain_events().empty()); // silently
}

// --- NodeSender -------------------------------------------------------------------------------

TEST_CASE("NodeSender: a message from another thread reaches on_async as a new cascade", "[sender]")
{
    Engine e(Registry{});
    Log log;
    NodeSender sender;
    const NodeId a = add_async(e, log, sender);
    const NodeId sink = add_sink(e, log, "sink");
    REQUIRE(e.connect(P(a), P(sink)).has_value());
    REQUIRE(sender.node() == a);
    {
        std::jthread t([&] { REQUIRE(sender.send(std::make_unique<Num>(5))); });
    }
    REQUIRE(log.lines.empty()); // nothing happens until the scheduler thread drains the inbox
    e.run_until(Time::from_millis(1));
    REQUIRE(log.lines == Lines{"a async 5", "sink:0=5"});
}

TEST_CASE("NodeSender: messages for a recreated or removed node are dropped", "[sender]")
{
    Engine e(Registry{});
    Log log;
    NodeSender old_sender;
    const NodeId a = add_async(e, log, old_sender);
    const std::uint32_t old_gen = old_sender.generation();
    NodeSender new_sender;
    REQUIRE(
        e.replace_instance(a, Instance::make<AsyncNode>(ports_of(0, 1), &new_sender, &log, "a2")));
    REQUIRE(new_sender.generation() != old_gen);
    REQUIRE(old_sender.send(std::make_unique<Num>(1))); // the engine is alive: the push succeeds…
    REQUIRE(new_sender.send(std::make_unique<Num>(2)));
    e.run_until(Time::from_millis(1));
    REQUIRE(log.lines == Lines{"a2 async 2"}); // …but the late one is dropped
    REQUIRE(e.remove_node(a).has_value());
    REQUIRE(new_sender.send(std::make_unique<Num>(3)));
    e.run_until(Time::from_millis(2));
    REQUIRE(log.lines.size() == 1);
}

TEST_CASE("send_value and payload_cast carry any type", "[sender]")
{
    struct Probe final : Node
    {
        std::vector<std::string> *got;
        NodeSender *sender;
        Probe(std::vector<std::string> *g, NodeSender *s)
            : got(g)
            , sender(s)
        {}
        void on_start(Ctx &ctx) override { *sender = ctx.sender(); }
        void on_async(Ctx &, AsyncMsg m) override
        {
            if (const auto *i = payload_cast<int>(m))
                got->push_back("int " + std::to_string(*i));
            else if (const auto *s = payload_cast<std::string>(m))
                got->push_back("string " + *s);
            else
                got->push_back("other");
        }
    };
    Engine e(Registry{});
    std::vector<std::string> got;
    NodeSender sender;
    e.add_instance(NodeDef("p"), Instance::make<Probe>(ports_of(0, 0), &got, &sender));
    REQUIRE(sender.send_value(42));
    REQUIRE(sender.send_value(std::string("hi")));
    REQUIRE(sender.send_value(1.5));
    REQUIRE(sender.send(std::make_unique<Num>(1)));
    e.run_until(Time::from_millis(1));
    REQUIRE(got == std::vector<std::string>{"int 42", "string hi", "other", "other"});

    AsyncMsg boxed = std::make_unique<PayloadBox<int>>(42);
    REQUIRE(*payload_cast<int>(boxed) == 42);
    REQUIRE(payload_cast<std::string>(boxed) == nullptr);
    REQUIRE(payload_cast<int>(AsyncMsg{}) == nullptr);
}

TEST_CASE("NodeSender and EngineHandle fail once the engine is gone", "[sender]")
{
    NodeSender sender;
    EngineHandle h;
    EngineHandle default_handle;
    Log log;
    {
        Engine e(Registry{});
        add_async(e, log, sender);
        h = e.handle();
        REQUIRE(h.send(PortRef{NodeId{1}, 0}, I(1)));
        REQUIRE(sender.send(std::make_unique<Num>(1)));
    }
    REQUIRE_FALSE(sender.send(std::make_unique<Num>(2)));
    REQUIRE_FALSE(h.send(PortRef{NodeId{1}, 0}, I(1)));
    REQUIRE_FALSE(h.call([](Engine &) {}));
    REQUIRE_FALSE(default_handle.send(PortRef{}, I(1)));
    REQUIRE_FALSE(NodeSender().send(std::make_unique<Num>(1)));
    REQUIRE(log.lines.empty());
}

// --- EngineHandle -----------------------------------------------------------------------------

TEST_CASE("EngineHandle: send delivers as a new cascade; call runs between cascades", "[handle]")
{
    Engine e(Registry{});
    Log log;
    const NodeId a = add_sink(e, log, "a");
    const EngineHandle h = e.handle();
    REQUIRE(h.send(P(a), I(1)));
    NodeId added;
    REQUIRE(h.call([&](Engine &eng) {
        log.add("call");
        added = eng.add_node(NodeDef("nothing"));
    }));
    REQUIRE(h.send(P(a), I(2)));
    e.run_until(Time::from_millis(1));
    REQUIRE(log.lines == Lines{"a:0=1", "call", "a:0=2"}); // FIFO with the sends
    REQUIRE(e.patch().graph.node(added) != nullptr);
}

TEST_CASE("EngineHandle: a call may edit the graph and run a cascade", "[handle]")
{
    Engine e(Registry{});
    Log log;
    const NodeId a = add_sink(e, log, "a");
    e.handle().call([&](Engine &eng) { eng.send(P(a), I(9)); });
    e.run_until(Time{0});
    REQUIRE(log.lines == Lines{"a:0=9"});
}

TEST_CASE("inbox messages take the real logical time in Real mode, not in Virtual", "[handle]")
{
    for (const ClockMode mode : {ClockMode::Virtual, ClockMode::Real}) {
        Engine e(Registry{}, mode);
        Time seen;
        const NodeId a = add_fn(e, "a", ports_of(1, 0), [&](FnNode &node) {
            node.input = [&](Ctx &ctx, std::size_t, const Value &) { seen = ctx.now(); };
        });
        std::this_thread::sleep_for(milliseconds(5));
        e.handle().send(P(a), I(1));
        e.run_until(Time{0});
        if (mode == ClockMode::Virtual)
            REQUIRE(seen == Time::zero());
        else
            REQUIRE(seen >= Time::from_millis(5));
    }
}

// --- real-time loop with threads (TSan) -------------------------------------------------------

TEST_CASE("run_realtime: many threads send; every message arrives, per-thread order kept",
          "[handle][concurrency]")
{
    Engine e(Registry{}, ClockMode::Real);
    constexpr int threads = 4, per_thread = 500;
    std::vector<std::vector<int>> seen(threads);
    const NodeId sink = add_fn(e, "sink", ports_of(1, 0), [&](FnNode &node) {
        node.input = [&](Ctx &, std::size_t, const Value &v) {
            const auto x = *v.as_i64();
            seen[static_cast<std::size_t>(x / 100000)].push_back(static_cast<int>(x % 100000));
        };
    });
    std::atomic<bool> stop{false};
    std::atomic<int> total{0};
    std::jthread loop([&] { e.run_realtime(stop, [](std::vector<EngineEvent>) {}); });
    {
        std::vector<std::jthread> senders;
        for (int t = 0; t < threads; ++t) {
            senders.emplace_back([&, t] {
                const EngineHandle h = e.handle();
                for (int i = 0; i < per_thread; ++i)
                    if (h.send(P(sink), I(t * 100000 + i)))
                        ++total;
            });
        }
    }
    std::atomic<bool> done{false};
    e.handle().call([&](Engine &) { done = true; }); // runs after everything sent before it
    for (int i = 0; i < 5000 && !done; ++i)
        std::this_thread::sleep_for(milliseconds(1));
    stop = true;
    loop.join();
    REQUIRE(total == threads * per_thread);
    for (int t = 0; t < threads; ++t) {
        REQUIRE(seen[static_cast<std::size_t>(t)].size() == static_cast<std::size_t>(per_thread));
        REQUIRE(std::ranges::is_sorted(seen[static_cast<std::size_t>(t)]));
    }
}

TEST_CASE("run_realtime: a message wakes an idle engine at once", "[handle][concurrency]")
{
    Engine e(Registry{}, ClockMode::Real);
    Limits l;
    l.run.max_idle = seconds(2);
    e.set_limits(l);
    std::atomic<bool> got{false}, stop{false};
    const NodeId a = add_fn(e, "a", ports_of(1, 0), [&](FnNode &node) {
        node.input = [&](Ctx &, std::size_t, const Value &) { got = true; };
    });
    std::jthread loop([&] { e.run_realtime(stop, [](std::vector<EngineEvent>) {}); });
    std::this_thread::sleep_for(milliseconds(30)); // the loop is asleep in wait_message
    const auto t0 = steady_clock::now();
    e.handle().send(P(a), I(1));
    while (!got && steady_clock::now() - t0 < seconds(5))
        std::this_thread::sleep_for(milliseconds(1));
    const auto waited = steady_clock::now() - t0;
    stop = true;
    e.handle().call([](Engine &) {}); // wake the loop so that it notices `stop` at once
    loop.join();
    REQUIRE(got);
    REQUIRE(waited < seconds(1));
}

TEST_CASE("run_realtime: timers fire on time and events are flushed to the callback",
          "[handle][concurrency]")
{
    Engine e(Registry{}, ClockMode::Real);
    std::vector<Time> fired;
    add_fn(e, "n", ports_of(0, 0), [&](FnNode &node) {
        node.start = [](Ctx &ctx) {
            ctx.post("started");
            ctx.schedule_in(milliseconds(20), 1);
        };
        node.timer = [&](Ctx &ctx, std::uint64_t) {
            fired.push_back(ctx.now());
            ctx.post("tick");
        };
    });
    std::atomic<bool> stop{false};
    std::vector<EngineEvent> events;
    std::jthread loop([&] {
        e.run_realtime(stop, [&](std::vector<EngineEvent> batch) {
            for (auto &ev : batch)
                events.push_back(std::move(ev));
        });
    });
    std::this_thread::sleep_for(milliseconds(100));
    stop = true;
    loop.join();
    REQUIRE(fired.size() == 1);
    REQUIRE(fired[0] == Time::from_millis(20));
    REQUIRE(events.size() == 2);
    REQUIRE(events[0].text == "started");
    REQUIRE(events[1].text == "tick");
    REQUIRE(e.metrics().lateness.count == 1);
}

// --- spawn and IoRuntime ----------------------------------------------------------------------

namespace {

struct Counters
{
    int started = 0, stopped = 0, destroyed = 0;
    NodeSender out;
};

class TestTask final : public IoTask
{
public:
    explicit TestTask(Counters *c)
        : c_(c)
    {}
    ~TestTask() override { ++c_->destroyed; }
    void start(NodeSender out) override
    {
        ++c_->started;
        c_->out = std::move(out);
    }
    void stop() override { ++c_->stopped; }

private:
    Counters *c_;
};

struct SpawnNode final : Node
{
    Counters *c;
    bool *result;
    SpawnNode(Counters *cc, bool *r)
        : c(cc)
        , result(r)
    {}
    void on_start(Ctx &ctx) override { *result = ctx.spawn(std::make_unique<TestTask>(c)); }
};

} // namespace

TEST_CASE("spawn: without a runtime it is an error and false", "[io]")
{
    Engine e(Registry{});
    Counters c;
    bool ok = true;
    const NodeId n =
        e.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 0), &c, &ok));
    REQUIRE_FALSE(ok);
    REQUIRE(*e.node_error(n) == "engine has no async runtime");
    REQUIRE(c.destroyed == 1); // the task was dropped, not leaked
    REQUIRE(c.started == 0);
}

TEST_CASE("spawn: NullIoRuntime behaves the same", "[io]")
{
    Engine e(Registry{});
    NullIoRuntime null;
    e.set_runtime(&null);
    Counters c;
    bool ok = true;
    const NodeId n =
        e.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 0), &c, &ok));
    REQUIRE_FALSE(ok);
    REQUIRE(*e.node_error(n) == "engine has no async runtime");
}

TEST_CASE("spawn: the task starts on the IO side, talks back through its sender", "[io]")
{
    ManualIoRuntime rt;
    Engine e(Registry{});
    e.set_runtime(&rt);
    Counters c;
    bool ok = false;
    Log log;
    NodeSender unused;
    const NodeId n =
        e.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 1), &c, &ok));
    REQUIRE(ok);
    REQUIRE(c.started == 0); // nothing runs until the IO thread gets to it
    REQUIRE(rt.step() == 1);
    REQUIRE(c.started == 1);
    REQUIRE(c.out.node() == n);
    // SpawnNode has no on_async: the message is dropped by the default; no crash, no error
    REQUIRE(c.out.send(std::make_unique<Num>(1)));
    e.run_until(Time::from_millis(1));
    REQUIRE(e.node_error(n) == nullptr);
    (void)unused;
    (void)log;
}

TEST_CASE("spawn: removing the node cancels its task (stop runs on the IO side)", "[io]")
{
    ManualIoRuntime rt;
    Engine e(Registry{});
    e.set_runtime(&rt);
    Counters c;
    bool ok = false;
    const NodeId n =
        e.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 0), &c, &ok));
    rt.step();
    REQUIRE(c.started == 1);
    REQUIRE(e.remove_node(n).has_value());
    REQUIRE(c.stopped == 0); // only queued
    rt.step();
    REQUIRE(c.stopped == 1);
    REQUIRE(c.destroyed == 1);
    rt.step(); // idempotent
    REQUIRE(c.stopped == 1);
    // the engine is not gone: a late send from the task reaches the inbox but the generation check
    // (node removed) drops it
    REQUIRE(c.out.send(std::make_unique<Num>(1)));
    e.run_until(Time::from_millis(1));
}

TEST_CASE("spawn: a task cancelled before it started is never started", "[io]")
{
    ManualIoRuntime rt;
    Engine e(Registry{});
    e.set_runtime(&rt);
    Counters c;
    bool ok = false;
    const NodeId n =
        e.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 0), &c, &ok));
    REQUIRE(e.remove_node(n).has_value());
    rt.step();
    REQUIRE(c.started == 0);
    REQUIRE(c.stopped == 0);
    REQUIRE(c.destroyed == 1);
}

TEST_CASE("spawn: recreating the node cancels the old task and starts the new one", "[io]")
{
    ManualIoRuntime rt;
    Engine e(Registry{});
    e.set_runtime(&rt);
    Counters c1, c2;
    bool ok1 = false, ok2 = false;
    const NodeId n =
        e.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 0), &c1, &ok1));
    rt.step();
    REQUIRE(e.replace_instance(n, Instance::make<SpawnNode>(ports_of(0, 0), &c2, &ok2)));
    rt.step();
    REQUIRE(c1.stopped == 1);
    REQUIRE(c2.started == 1);
    REQUIRE(c2.stopped == 0);
    REQUIRE(rt.started() == 2);
    REQUIRE(rt.stopped() == 1);
}

TEST_CASE("T6: engine first, then the runtime; the destructor cancels tasks, shutdown stops them",
          "[io]")
{
    ManualIoRuntime rt;
    Counters c;
    NodeSender after;
    {
        Engine e(Registry{});
        e.set_runtime(&rt);
        bool ok = false;
        e.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 0), &c, &ok));
        rt.step();
        after = c.out;
        REQUIRE(c.started == 1);
    } // engine destroyed: its tasks are cancelled
    REQUIRE_FALSE(after.send(std::make_unique<Num>(1))); // the inbox is closed
    REQUIRE(c.stopped == 0);
    rt.shutdown();
    REQUIRE(c.stopped == 1);
    REQUIRE(c.destroyed == 1);
    // a runtime that has shut down refuses new tasks (spawn then reports the error)
    Engine e2(Registry{});
    e2.set_runtime(&rt);
    Counters c2;
    bool ok = true;
    const NodeId n =
        e2.add_instance(NodeDef("s"), Instance::make<SpawnNode>(ports_of(0, 0), &c2, &ok));
    REQUIRE_FALSE(ok);
    REQUIRE(*e2.node_error(n) == "engine has no async runtime");
}

TEST_CASE("IoHandle: default is invalid; finished is true after stop", "[io]")
{
    IoHandle none;
    REQUIRE_FALSE(none.valid());
    REQUIRE(none.finished());
    none.cancel(); // no-op
    ManualIoRuntime rt;
    Counters c;
    IoHandle h = rt.run(std::make_unique<TestTask>(&c), NodeSender());
    REQUIRE(h.valid());
    REQUIRE_FALSE(h.finished());
    rt.step();
    REQUIRE(c.started == 1);
    h.cancel();
    h.cancel();
    rt.step();
    REQUIRE(h.finished());
    REQUIRE(c.stopped == 1);
    // the handle outlives the runtime without trouble
    IoHandle late;
    {
        ManualIoRuntime short_lived;
        late = short_lived.run(std::make_unique<TestTask>(&c), NodeSender());
    }
    late.cancel();
    REQUIRE(late.finished());
}

TEST_CASE("ManualIoRuntime: post runs on step, cancel from another thread is safe",
          "[io][concurrency]")
{
    ManualIoRuntime rt;
    int ran = 0;
    rt.post([&] { ++ran; });
    rt.post([&] { ++ran; });
    REQUIRE(ran == 0);
    REQUIRE(rt.step() == 2);
    REQUIRE(ran == 2);

    Counters c;
    IoHandle h = rt.run(std::make_unique<TestTask>(&c), NodeSender());
    std::jthread t([&] { h.cancel(); });
    t.join();
    rt.step();
    REQUIRE(h.finished());
    REQUIRE(c.started + c.stopped <= 2);
    REQUIRE(c.destroyed == 1);
}
