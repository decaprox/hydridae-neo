// Logical time of the scheduler (03-engine §4, ADR-0002).
#pragma once

#include <chrono>
#include <compare>
#include <cstdint>
#include <limits>
#include <string>

namespace hy {

/// Nanoseconds since engine start. Monotonic: the scheduler never moves it backwards.
/// Arithmetic saturates; negative durations count as zero.
struct Time
{
    std::uint64_t ns = 0;

    static constexpr Time zero() noexcept { return Time{0}; }
    static constexpr Time max() noexcept { return Time{std::numeric_limits<std::uint64_t>::max()}; }

    static constexpr Time from_millis(std::uint64_t ms) noexcept
    {
        constexpr std::uint64_t limit = std::numeric_limits<std::uint64_t>::max() / 1'000'000;
        return Time{ms > limit ? std::numeric_limits<std::uint64_t>::max() : ms * 1'000'000};
    }
    static constexpr Time from_duration(std::chrono::nanoseconds d) noexcept
    {
        return Time{d.count() < 0 ? 0 : static_cast<std::uint64_t>(d.count())};
    }

    constexpr double as_millis_f64() const noexcept { return static_cast<double>(ns) / 1e6; }

    /// `*this - other`, zero when `other` is later.
    constexpr std::chrono::nanoseconds saturating_sub(Time other) const noexcept
    {
        const std::uint64_t d = ns > other.ns ? ns - other.ns : 0;
        constexpr auto cap = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        return std::chrono::nanoseconds(static_cast<std::int64_t>(d > cap ? cap : d));
    }

    friend constexpr Time operator+(Time t, std::chrono::nanoseconds d) noexcept
    {
        if (d.count() <= 0)
            return t;
        const auto add = static_cast<std::uint64_t>(d.count());
        return Time{add > std::numeric_limits<std::uint64_t>::max() - t.ns
                        ? std::numeric_limits<std::uint64_t>::max()
                        : t.ns + add};
    }
    friend constexpr std::chrono::nanoseconds operator-(Time a, Time b) noexcept
    {
        return a.saturating_sub(b);
    }
    friend constexpr auto operator<=>(const Time &, const Time &) = default;
};

/// `1.500ms` (Rust `Display` of `Time`).
std::string to_string(Time t);

/// A millisecond value (a node argument) as a duration: negative and non-finite -> zero; rounded
/// to the nearest nanosecond, saturating.
std::chrono::nanoseconds millis(double ms) noexcept;

} // namespace hy
