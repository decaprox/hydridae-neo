// Event queue with logical time, clock modes and the run loops (03-engine §4, §6).
//
// The queue is a min-heap on (time, seq): events of one time run in the order they were scheduled
// (FIFO). Timers are cancelled lazily. The loops are written against LoopHost, which the engine
// implements (inbox, cascade); tests implement it with a stub.
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_set>
#include <variant>
#include <vector>

#include "hy/core/graph.hpp"
#include "hy/core/timestamp.hpp"
#include "hy/core/value.hpp"
#include "hy/engine/metrics.hpp"
#include "hy/engine/time.hpp"

namespace hy {

enum class ClockMode : std::uint8_t {
    Real,   // logical time follows the monotonic system clock
    Virtual // logical time moves only through run_until / advance (tests, offline runs)
};

/// Handle of a scheduled timer; its value is the sequence number of the queue entry.
struct TimerId
{
    std::uint64_t v = 0;
    friend bool operator==(const TimerId &, const TimerId &) = default;
};

struct TimerEvent
{
    NodeId node;
    std::uint32_t generation = 0;
    std::uint64_t token = 0;
    TimerId id;
};

struct DeliverEvent
{
    PortRef to;
    Value value;
};

using Scheduled = std::variant<TimerEvent, DeliverEvent>;

struct Entry
{
    Time time;
    std::uint64_t seq = 0;
    Scheduled event;
};

class Scheduler
{
public:
    explicit Scheduler(ClockMode mode = ClockMode::Virtual);

    ClockMode mode() const noexcept { return mode_; }

    /// Current logical time.
    Time now() const noexcept { return now_; }
    /// Moves time forward: now = max(now, t).
    void advance_to(Time t) noexcept { now_ = now_ < t ? t : now_; }

    /// Schedules a timer; a time in the past is clamped to `now`.
    TimerId timer(Time time, NodeId node, std::uint32_t generation, std::uint64_t token);
    /// Schedules a delivery; a time in the past is clamped to `now`.
    void deliver(Time time, PortRef to, Value value);
    /// Lazy: the entry is dropped when it reaches the top of the queue.
    void cancel(TimerId id);

    /// Time of the earliest live event (cancelled timers on top are dropped).
    std::optional<Time> peek_time();
    /// Pops the earliest live event if its time is <= `until`.
    std::optional<Entry> pop_due(Time until);
    /// Queued entries, cancelled timers included.
    std::size_t size() const noexcept { return heap_.size(); }

    /// Wall-clock time of logical zero (by default the moment the scheduler was created).
    Timestamp wall_base() const noexcept { return wall_base_; }
    void set_wall_base(Timestamp base) noexcept { wall_base_ = base; }
    Timestamp wall_time() const noexcept
    {
        return wall_base_.add_nanos(static_cast<std::int64_t>(clamp_i64(now_.ns)));
    }

    /// Logical time of the monotonic clock: nanoseconds since the scheduler was created.
    Time real_now() const noexcept;
    /// An external event (inbox message) happened: in the Real mode now = max(now, real_now); in
    /// the Virtual mode time does not move.
    void note_external() noexcept;

private:
    static std::uint64_t clamp_i64(std::uint64_t v) noexcept
    {
        constexpr auto cap = static_cast<std::uint64_t>(INT64_MAX);
        return v > cap ? cap : v;
    }
    void push(Entry e);

    ClockMode mode_;
    std::vector<Entry> heap_; // std::push_heap / pop_heap with a reversed comparison
    std::uint64_t seq_ = 0;
    std::unordered_set<std::uint64_t> cancelled_;
    Time now_;
    Timestamp wall_base_;
    std::chrono::steady_clock::time_point start_;
};

/// What the run loops need from the engine. Everything runs on the scheduler thread.
class LoopHost
{
public:
    virtual ~LoopHost() = default;
    /// Handles every message that is in the inbox (calling Scheduler::note_external before each).
    virtual void drain_inbox() = 0;
    /// One queue entry: a timer (if the node generation still matches) or a delivery; then the
    /// cascade.
    virtual void dispatch(Entry entry) = 0;
    /// Real clock: waits up to `timeout` for an inbox message and handles one if it comes
    /// (note_external first). Returns whether a message was handled.
    virtual bool wait_message(std::chrono::nanoseconds timeout) = 0;
    /// Engine events (for clients) are waiting / are handed to the caller's on_events.
    virtual bool has_events() const = 0;
    virtual void flush_events() = 0;
};

struct RunLimits
{
    // 50 us (Rust: 300): the thread's timer slack is 1 ns (Linux), so sleeping is precise enough
    std::chrono::nanoseconds spin{std::chrono::microseconds(50)};
    std::chrono::nanoseconds max_idle{std::chrono::milliseconds(50)}; // how often `stop` is checked
};

/// Virtual clock: processes everything up to logical time `t` (inclusive) without sleeping.
/// Repeats { drain_inbox; pop an event with time <= t; now = max(now, event.time); dispatch } while
/// there are events, then now = max(now, t). Events scheduled while running are processed too.
void run_until(Scheduler &s, LoopHost &host, Time t);

/// run_until(now + d).
void advance(Scheduler &s, LoopHost &host, std::chrono::nanoseconds d);

/// Real clock: runs until `stop` is set. Per iteration: dispatch what is due (recording lateness
/// into `lateness`), drain_inbox, flush events, then wait for the next event or message: a long
/// wait sleeps on the inbox, a short one (<= limits.spin) spins.
void run_realtime(Scheduler &s, LoopHost &host, const std::atomic<bool> &stop, Jitter &lateness,
                  RunLimits limits = {});

} // namespace hy
