// Wall-clock time in values (02-core §10): nanoseconds since the Unix epoch, UTC.
#pragma once

#include <compare>
#include <cstdint>
#include <limits>

namespace hy {

struct Timestamp
{
    std::int64_t ns_since_epoch = 0;

    static Timestamp now();

    /// Saturating addition.
    Timestamp add_nanos(std::int64_t d) const noexcept
    {
        std::int64_t r;
        if (__builtin_add_overflow(ns_since_epoch, d, &r)) {
            r = d < 0 ? std::numeric_limits<std::int64_t>::min()
                      : std::numeric_limits<std::int64_t>::max();
        }
        return Timestamp{r};
    }

    friend bool operator==(const Timestamp &, const Timestamp &) = default;
    friend auto operator<=>(const Timestamp &, const Timestamp &) = default;
};

} // namespace hy
