// Scheduler metrics: timing lateness (jitter), 03-engine §16. Throughput counters come with the
// cascade (M2-03).
#pragma once

#include <array>
#include <chrono>
#include <cstdint>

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

} // namespace hy
