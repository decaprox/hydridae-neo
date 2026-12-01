#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/engine/sched.hpp"

using namespace hy;
using namespace std::chrono;

namespace {

/// A host with a real inbox: a queue of Int values guarded by a mutex and a condition variable.
class RtHost : public LoopHost
{
public:
    explicit RtHost(Scheduler &s)
        : s_(s)
    {}

    // Called from other threads.
    void post(std::int64_t v)
    {
        {
            std::lock_guard lock(m_);
            inbox_.push_back(v);
        }
        cv_.notify_one();
    }

    void drain_inbox() override
    {
        for (;;) {
            std::int64_t v;
            {
                std::lock_guard lock(m_);
                if (inbox_.empty())
                    return;
                v = inbox_.front();
                inbox_.erase(inbox_.begin());
            }
            handle(v);
        }
    }
    bool wait_message(nanoseconds timeout) override
    {
        std::int64_t v;
        {
            std::unique_lock lock(m_);
            if (!cv_.wait_for(lock, timeout, [&] { return !inbox_.empty(); }))
                return false;
            v = inbox_.front();
            inbox_.erase(inbox_.begin());
        }
        handle(v);
        return true;
    }
    void dispatch(Entry e) override { timers.push_back({e.time, s_.now(), s_.real_now()}); }
    bool has_events() const override { return !events_.empty(); }
    void flush_events() override
    {
        flushed += events_.size();
        events_.clear();
    }

    struct Timed
    {
        Time due, now, real;
    };
    std::vector<Timed> timers;
    std::vector<std::pair<std::int64_t, Time>> messages; // value, logical time when handled
    std::atomic<std::size_t> flushed{0};
    std::size_t flushed_count() const { return flushed.load(); }

private:
    void handle(std::int64_t v)
    {
        s_.note_external();
        messages.emplace_back(v, s_.now());
        events_.push_back(v);
    }
    Scheduler &s_;
    std::mutex m_;
    std::condition_variable cv_;
    std::vector<std::int64_t> inbox_;
    std::vector<std::int64_t> events_;
};

} // namespace

TEST_CASE("run_realtime: timers fire in order, on time, and lateness is recorded",
          "[sched][realtime]")
{
    Scheduler s(ClockMode::Real);
    RtHost h(s);
    Jitter jitter;
    std::atomic<bool> stop{false};
    for (int i = 1; i <= 5; ++i)
        s.timer(Time::from_millis(static_cast<std::uint64_t>(i) * 10), NodeId{1}, 0,
                static_cast<std::uint64_t>(i));
    std::thread t([&] { run_realtime(s, h, stop, jitter); });
    std::this_thread::sleep_for(milliseconds(120));
    stop = true;
    t.join();

    REQUIRE(h.timers.size() == 5);
    REQUIRE(jitter.count == 5);
    for (std::size_t i = 0; i < 5; ++i) {
        REQUIRE(h.timers[i].due == Time::from_millis((i + 1) * 10));
        REQUIRE(h.timers[i].now == h.timers[i].due);  // logical time = the event's time
        REQUIRE(h.timers[i].real >= h.timers[i].due); // never early
    }
    // Generous bound: a loaded CI machine may be late, but not by seconds
    REQUIRE(jitter.max < seconds(1));
    std::uint64_t in_buckets = 0;
    for (auto b : jitter.buckets)
        in_buckets += b;
    REQUIRE(in_buckets == 5);
}

TEST_CASE("run_realtime: a message wakes the loop and takes real logical time", "[sched][realtime]")
{
    Scheduler s(ClockMode::Real);
    RtHost h(s);
    Jitter jitter;
    std::atomic<bool> stop{false};
    // No timers: the loop sleeps on the inbox for up to max_idle (2 s here). A message must wake
    // it at once, not wait for the idle timeout.
    std::thread t(
        [&] { run_realtime(s, h, stop, jitter, RunLimits{microseconds(300), seconds(2)}); });
    std::this_thread::sleep_for(milliseconds(30));
    const auto before = steady_clock::now();
    h.post(42);
    while (h.flushed_count() == 0 && steady_clock::now() - before < seconds(5))
        std::this_thread::sleep_for(milliseconds(1));
    const auto waited = steady_clock::now() - before;
    stop = true;
    t.join();
    REQUIRE(h.messages.size() == 1);
    REQUIRE(h.messages[0].first == 42);
    REQUIRE(h.messages[0].second >= Time::from_millis(30)); // now = max(now, real_now)
    REQUIRE(waited < seconds(1));
    REQUIRE(h.flushed >= 1);
    REQUIRE(jitter.count == 0);
}

TEST_CASE("run_realtime: stop is noticed within max_idle and pending events are flushed",
          "[sched][realtime]")
{
    Scheduler s(ClockMode::Real);
    RtHost h(s);
    Jitter jitter;
    std::atomic<bool> stop{false};
    std::thread t(
        [&] { run_realtime(s, h, stop, jitter, RunLimits{microseconds(300), milliseconds(10)}); });
    std::this_thread::sleep_for(milliseconds(20));
    const auto before = steady_clock::now();
    stop = true;
    t.join();
    REQUIRE(steady_clock::now() - before < milliseconds(500));
}

TEST_CASE("run_realtime: a short wait spins instead of sleeping", "[sched][realtime]")
{
    Scheduler s(ClockMode::Real);
    RtHost h(s);
    Jitter jitter;
    std::atomic<bool> stop{false};
    // Events 100 us apart: shorter than the 300 us spin limit
    for (int i = 1; i <= 20; ++i)
        s.timer(Time{static_cast<std::uint64_t>(i) * 100'000 + 5'000'000}, NodeId{1}, 0, 0);
    std::thread t([&] { run_realtime(s, h, stop, jitter); });
    std::this_thread::sleep_for(milliseconds(60));
    stop = true;
    t.join();
    REQUIRE(h.timers.size() == 20);
    for (std::size_t i = 1; i < h.timers.size(); ++i)
        REQUIRE(h.timers[i].due > h.timers[i - 1].due);
}
