#include "hy/engine/time.hpp"

#include <cmath>
#include <cstdio>

namespace hy {

std::string to_string(Time t)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.3fms", t.as_millis_f64());
    return buf;
}

std::chrono::nanoseconds millis(double ms) noexcept
{
    if (!std::isfinite(ms) || ms <= 0.0)
        return std::chrono::nanoseconds::zero();
    const double ns = std::nearbyint(ms * 1e6); // ties to even, like Duration::from_secs_f64
    constexpr double cap = 9.2e18;
    return std::chrono::nanoseconds(ns >= cap ? INT64_MAX : static_cast<std::int64_t>(ns));
}

} // namespace hy
