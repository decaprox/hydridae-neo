#include <functional>
#include <thread>
#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/engine/sched.hpp"

using namespace hy;
using namespace std::chrono;

namespace {

PortRef P(std::uint32_t node, std::uint16_t port = 0)
{
    return PortRef{NodeId{node}, port};
}

struct Fired
{
    Time at;  // logical time when it was dispatched
    Time due; // entry.time
    bool is_timer;
    std::uint64_t token; // timer token, or the Int value of a delivery
    std::uint32_t generation;
};

/// A host that records what was dispatched and can run hooks.
class Host : public LoopHost
{
public:
    explicit Host(Scheduler &s)
        : s_(s)
    {}
    std::vector<Fired> fired;
    std::function<void(const Fired &)> on_dispatch;
    std::function<void()> on_drain;
    int drains = 0;

    void drain_inbox() override
    {
        ++drains;
        if (on_drain)
            on_drain();
    }
    void dispatch(Entry e) override
    {
        Fired f{s_.now(), e.time, false, 0, 0};
        if (const auto *t = std::get_if<TimerEvent>(&e.event)) {
            f.is_timer = true;
            f.token = t->token;
            f.generation = t->generation;
        } else {
            f.token = static_cast<std::uint64_t>(
                *std::get<DeliverEvent>(e.event).value.get_if<std::int64_t>());
        }
        fired.push_back(f);
        if (on_dispatch)
            on_dispatch(f);
    }
    bool wait_message(std::chrono::nanoseconds) override { return false; }
    bool has_events() const override { return false; }
    void flush_events() override {}

    std::vector<std::uint64_t> tokens() const
    {
        std::vector<std::uint64_t> v;
        for (const Fired &f : fired)
            v.push_back(f.token);
        return v;
    }

private:
    Scheduler &s_;
};

Time ms(std::uint64_t n)
{
    return Time::from_millis(n);
}

} // namespace

TEST_CASE("sched: FIFO for equal times, and lazy cancel", "[sched]")
{
    Scheduler s;
    const NodeId n{1};
    const TimerId a = s.timer(Time{10}, n, 0, 1);
    s.timer(Time{10}, n, 0, 2);
    s.timer(Time{5}, n, 0, 3);
    s.cancel(a);
    REQUIRE(s.size() == 3); // the cancelled one is still queued
    std::vector<std::uint64_t> tokens;
    while (auto e = s.pop_due(Time{100}))
        tokens.push_back(std::get<TimerEvent>(e->event).token);
    REQUIRE(tokens == std::vector<std::uint64_t>{3, 2});
    REQUIRE(s.size() == 0);
}

TEST_CASE("sched: timers and deliveries share one order", "[sched]")
{
    Scheduler s;
    s.deliver(Time{10}, P(1), Value::from(1));
    s.timer(Time{10}, NodeId{1}, 0, 2);
    s.deliver(Time{10}, P(1), Value::from(3));
    s.deliver(Time{9}, P(1), Value::from(4));
    Host h(s);
    run_until(s, h, Time{10});
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{4, 1, 2, 3});
}

TEST_CASE("sched: sequence numbers start at 1 and TimerId is the sequence number", "[sched]")
{
    Scheduler s;
    REQUIRE(s.timer(Time{1}, NodeId{1}, 0, 0).v == 1);
    s.deliver(Time{1}, P(1), Value());
    REQUIRE(s.timer(Time{1}, NodeId{1}, 0, 0).v == 3);
    auto first = s.pop_due(Time{1});
    REQUIRE(first->seq == 1);
    REQUIRE(s.pop_due(Time{1})->seq == 2);
}

TEST_CASE("sched: a time in the past is clamped to now", "[sched]")
{
    Scheduler s;
    Host h(s);
    run_until(s, h, ms(100));
    REQUIRE(s.now() == ms(100));
    s.timer(ms(1), NodeId{1}, 0, 1);
    s.deliver(Time{0}, P(1), Value::from(2));
    REQUIRE(s.peek_time() == ms(100));
    // and they keep their order
    run_until(s, h, ms(100));
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{1, 2});
    REQUIRE(h.fired[0].due == ms(100));
}

TEST_CASE("sched: peek_time drops cancelled timers on top", "[sched]")
{
    Scheduler s;
    REQUIRE_FALSE(s.peek_time().has_value());
    const TimerId a = s.timer(Time{5}, NodeId{1}, 0, 1);
    const TimerId b = s.timer(Time{6}, NodeId{1}, 0, 2);
    s.timer(Time{9}, NodeId{1}, 0, 3);
    s.cancel(a);
    s.cancel(b);
    REQUIRE(s.peek_time() == Time{9});
    REQUIRE(s.size() == 1);
    // cancelling everything leaves nothing
    Scheduler t;
    t.cancel(t.timer(Time{1}, NodeId{1}, 0, 1));
    REQUIRE_FALSE(t.peek_time().has_value());
    REQUIRE_FALSE(t.pop_due(Time::max()).has_value());
}

TEST_CASE("sched: cancel does not touch deliveries or other timers", "[sched]")
{
    Scheduler s;
    s.deliver(Time{1}, P(1), Value::from(7));
    const TimerId a = s.timer(Time{2}, NodeId{1}, 0, 1);
    s.timer(Time{3}, NodeId{1}, 0, 2);
    s.cancel(TimerId{999}); // unknown id: no effect
    s.cancel(a);
    Host h(s);
    run_until(s, h, Time{10});
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{7, 2});
}

TEST_CASE("sched: pop_due respects the limit", "[sched]")
{
    Scheduler s;
    s.timer(Time{10}, NodeId{1}, 0, 1);
    REQUIRE_FALSE(s.pop_due(Time{9}).has_value());
    REQUIRE(s.size() == 1);
    REQUIRE(s.pop_due(Time{10}).has_value()); // inclusive
}

TEST_CASE("run_until: runs events up to t inclusive and sets now = t", "[sched][loop]")
{
    Scheduler s;
    Host h(s);
    s.timer(ms(10), NodeId{1}, 0, 1);
    s.timer(ms(20), NodeId{1}, 0, 2);
    s.timer(ms(30), NodeId{1}, 0, 3);
    run_until(s, h, ms(20));
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{1, 2});
    REQUIRE(s.now() == ms(20));
    REQUIRE(s.peek_time() == ms(30));
    // dispatch sees the time of the event, not of the limit
    REQUIRE(h.fired[0].at == ms(10));
    REQUIRE(h.fired[1].at == ms(20));
    run_until(s, h, ms(25)); // nothing new; the time moves anyway
    REQUIRE(s.now() == ms(25));
    run_until(s, h, ms(5)); // never backwards
    REQUIRE(s.now() == ms(25));
    REQUIRE(h.fired.size() == 2);
}

TEST_CASE("run_until: events scheduled while running are run too", "[sched][loop]")
{
    Scheduler s;
    Host h(s);
    s.timer(ms(10), NodeId{1}, 0, 1);
    h.on_dispatch = [&](const Fired &f) {
        if (f.token == 1) {
            s.timer(f.at + milliseconds(5), NodeId{1}, 0, 2);   // inside the window
            s.timer(f.at + milliseconds(500), NodeId{1}, 0, 3); // outside
            s.deliver(Time{0}, P(1), Value::from(4));           // the past: runs "now"
        }
    };
    run_until(s, h, ms(100));
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{1, 4, 2});
    REQUIRE(h.fired[1].at == ms(10));
    REQUIRE(h.fired[2].at == ms(15));
    REQUIRE(s.peek_time() == ms(510));
}

TEST_CASE("run_until: the inbox is drained before every pop", "[sched][loop]")
{
    Scheduler s;
    Host h(s);
    s.timer(ms(1), NodeId{1}, 0, 1);
    s.timer(ms(2), NodeId{1}, 0, 2);
    int injected = 0;
    // a message arrives in the inbox and schedules something earlier than the next entry
    h.on_drain = [&] {
        if (h.fired.size() == 1 && injected == 0) {
            ++injected;
            s.deliver(Time{0}, P(1), Value::from(9));
        }
    };
    run_until(s, h, ms(10));
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{1, 9, 2});
    REQUIRE(h.drains == 4); // before each of the 3 pops and before the failed one
}

TEST_CASE("run_until: with nothing queued the inbox is still drained", "[sched][loop]")
{
    Scheduler s;
    Host h(s);
    run_until(s, h, ms(1));
    REQUIRE(h.drains == 1);
    REQUIRE(s.now() == ms(1));
}

TEST_CASE("advance: run_until(now + d)", "[sched][loop]")
{
    Scheduler s;
    Host h(s);
    s.timer(ms(5), NodeId{1}, 0, 1);
    s.timer(ms(15), NodeId{1}, 0, 2);
    advance(s, h, milliseconds(10));
    REQUIRE(s.now() == ms(10));
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{1});
    advance(s, h, milliseconds(10));
    REQUIRE(s.now() == ms(20));
    REQUIRE(h.tokens() == std::vector<std::uint64_t>{1, 2});
    advance(s, h, nanoseconds(-5)); // negative counts as zero
    REQUIRE(s.now() == ms(20));
}

TEST_CASE("run_until: the generation travels with the timer", "[sched][loop]")
{
    // The scheduler does not interpret it: the engine compares it with the node's generation.
    Scheduler s;
    Host h(s);
    s.timer(Time{1}, NodeId{1}, 7, 1);
    run_until(s, h, Time{1});
    REQUIRE(h.fired[0].generation == 7);
}

TEST_CASE("sched: wall time is wall_base + now", "[sched]")
{
    Scheduler s;
    s.set_wall_base(Timestamp{1'000'000'000'000});
    REQUIRE(s.wall_base() == Timestamp{1'000'000'000'000});
    REQUIRE(s.wall_time() == Timestamp{1'000'000'000'000});
    Host h(s);
    run_until(s, h, ms(2));
    REQUIRE(s.wall_time() == Timestamp{1'000'002'000'000});
    // The default base is "now at creation"
    const Timestamp before = Timestamp::now();
    Scheduler t;
    REQUIRE(t.wall_base() >= before);
    REQUIRE(t.wall_base() <= Timestamp::now());
}

TEST_CASE("sched: external events and the clock mode", "[sched]")
{
    Scheduler v(ClockMode::Virtual);
    REQUIRE(v.mode() == ClockMode::Virtual);
    std::this_thread::sleep_for(milliseconds(2));
    v.note_external();
    REQUIRE(v.now() == Time::zero()); // virtual time moves only through run_until

    Scheduler r(ClockMode::Real);
    REQUIRE(r.mode() == ClockMode::Real);
    std::this_thread::sleep_for(milliseconds(2));
    r.note_external();
    REQUIRE(r.now() >= ms(2));
    const Time t = r.now();
    r.note_external();
    REQUIRE(r.now() >= t); // never backwards
    r.advance_to(Time::zero());
    REQUIRE(r.now() >= t);
}

TEST_CASE("sched: real_now is monotonic and starts near zero", "[sched]")
{
    Scheduler s(ClockMode::Real);
    const Time a = s.real_now();
    const Time b = s.real_now();
    REQUIRE(a < ms(1000));
    REQUIRE(b >= a);
}

TEST_CASE("sched: many events keep (time, seq) order", "[sched]")
{
    Scheduler s;
    Host h(s);
    // times 0..9 repeated, scheduled in a scrambled order
    for (int round = 0; round < 50; ++round)
        for (int t = 9; t >= 0; --t)
            s.deliver(Time{static_cast<std::uint64_t>(t)}, P(1), Value::from(t * 1000 + round));
    run_until(s, h, Time{100});
    REQUIRE(h.fired.size() == 500);
    for (std::size_t i = 1; i < h.fired.size(); ++i) {
        const auto &a = h.fired[i - 1];
        const auto &b = h.fired[i];
        REQUIRE((a.due < b.due || (a.due == b.due && a.token < b.token)));
    }
}
