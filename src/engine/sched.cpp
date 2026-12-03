#include "hy/engine/sched.hpp"

#ifdef __linux__
#include <sys/prctl.h>
#endif

#include <algorithm>
#include <thread>

namespace hy {
namespace {

// std heap functions build a max-heap: reverse the order so the earliest (time, seq) is on top.
bool later(const Entry &a, const Entry &b) noexcept
{
    return a.time != b.time ? a.time > b.time : a.seq > b.seq;
}

} // namespace

Scheduler::Scheduler(ClockMode mode)
    : mode_(mode)
    , wall_base_(Timestamp::now())
    , start_(std::chrono::steady_clock::now())
{}

void Scheduler::push(Entry e)
{
    heap_.push_back(std::move(e));
    std::ranges::push_heap(heap_, later);
}

TimerId Scheduler::timer(Time time, NodeId node, std::uint32_t generation, std::uint64_t token)
{
    const std::uint64_t seq = ++seq_;
    const TimerId id{seq};
    push({std::max(time, now_), seq, TimerEvent{node, generation, token, id}});
    return id;
}

void Scheduler::deliver(Time time, PortRef to, Value value)
{
    const std::uint64_t seq = ++seq_;
    push({std::max(time, now_), seq, DeliverEvent{to, std::move(value)}});
}

void Scheduler::cancel(TimerId id)
{
    cancelled_.insert(id.v);
}

std::optional<Time> Scheduler::peek_time()
{
    while (!heap_.empty()) {
        const Entry &top = heap_.front();
        if (const auto *t = std::get_if<TimerEvent>(&top.event); t && cancelled_.erase(t->id.v)) {
            std::ranges::pop_heap(heap_, later);
            heap_.pop_back();
            continue;
        }
        return top.time;
    }
    return std::nullopt;
}

std::optional<Entry> Scheduler::pop_due(Time until)
{
    const auto t = peek_time();
    if (!t || *t > until)
        return std::nullopt;
    std::ranges::pop_heap(heap_, later);
    Entry e = std::move(heap_.back());
    heap_.pop_back();
    return e;
}

Time Scheduler::real_now() const noexcept
{
    return Time::from_duration(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - start_));
}

void Scheduler::note_external() noexcept
{
    if (mode_ == ClockMode::Real)
        advance_to(real_now());
}

void run_until(Scheduler &s, LoopHost &host, Time t)
{
    for (;;) {
        host.drain_inbox();
        auto e = s.pop_due(t);
        if (!e)
            break;
        s.advance_to(e->time);
        host.dispatch(std::move(*e));
    }
    s.advance_to(t);
}

void advance(Scheduler &s, LoopHost &host, std::chrono::nanoseconds d)
{
    run_until(s, host, s.now() + d);
}

void run_realtime(Scheduler &s, LoopHost &host, const std::atomic<bool> &stop, Jitter &lateness,
                  RunLimits limits)
{
    using clock = std::chrono::steady_clock;
#ifdef __linux__
    // timed waits of this thread wake within microseconds, not the default 50 us of slack: the
    // spin before an event can stay short (a long spin burns the CPU of a fast metro)
    ::prctl(PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
#endif
    while (!stop.load(std::memory_order_relaxed)) {
        const Time real = s.real_now();
        while (auto e = s.pop_due(real)) {
            lateness.record(s.real_now().saturating_sub(e->time));
            s.advance_to(e->time);
            host.dispatch(std::move(*e));
        }
        host.drain_inbox();
        if (host.has_events())
            host.flush_events();

        const Time after = s.real_now();
        const auto next = s.peek_time();
        const std::chrono::nanoseconds wait =
            std::min(next ? *next - after : limits.max_idle, limits.max_idle);
        if (wait > limits.spin) {
            host.wait_message(wait - limits.spin);
        } else if (wait.count() > 0) {
            const auto deadline = clock::now() + wait;
            while (clock::now() < deadline)
                std::this_thread::yield();
        }
    }
    if (host.has_events())
        host.flush_events();
}

} // namespace hy
