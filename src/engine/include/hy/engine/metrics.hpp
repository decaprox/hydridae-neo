// Scheduler metrics: timing lateness (jitter), 03-engine §16. Throughput counters come with the
// cascade (M2-03).
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

namespace hy {

/// Upper bounds of the lateness buckets; the last bucket is open-ended.
inline constexpr std::array<std::chrono::nanoseconds, 6> jitter_buckets{
    std::chrono::microseconds(50), std::chrono::microseconds(100), std::chrono::microseconds(500),
    std::chrono::milliseconds(1),  std::chrono::milliseconds(5),   std::chrono::milliseconds(10)};

/// How late timed events were dispatched relative to their logical time (real-time mode only).
struct Jitter
{
    std::uint64_t count = 0;
    std::chrono::nanoseconds total{0};
    std::chrono::nanoseconds max{0};
    std::array<std::uint64_t, jitter_buckets.size() + 1> buckets{};

    void record(std::chrono::nanoseconds late) noexcept;
    std::chrono::nanoseconds mean() const noexcept;
    friend bool operator==(const Jitter &, const Jitter &) = default;
};

struct Metrics
{
    std::uint64_t cascades = 0;
    std::uint64_t deliveries = 0;
    std::uint64_t aborted_cascades = 0;
    std::size_t max_stack = 0;
    Jitter lateness;
    friend bool operator==(const Metrics &, const Metrics &) = default;
};

/// Rust `Debug` of a Duration: `1.5ms`, `700µs`, `0ns`.
std::string duration_debug(std::chrono::nanoseconds d);

/// The `--stats` text, line for line as the Rust `Display`:
///   cascades: N, deliveries: N, aborted: N, max stack: N
///   timed events: N, lateness mean D, max D
///   one line per bucket
std::string to_string(const Metrics &m);

} // namespace hy
