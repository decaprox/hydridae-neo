#include "hy/engine/metrics.hpp"

#include <algorithm>

namespace hy {

void Jitter::record(std::chrono::nanoseconds late) noexcept
{
    ++count;
    total += late;
    max = std::max(max, late);
    const auto it = std::ranges::find_if(jitter_buckets, [late](auto b) { return late <= b; });
    ++buckets[static_cast<std::size_t>(it - jitter_buckets.begin())];
}

std::chrono::nanoseconds Jitter::mean() const noexcept
{
    return count == 0 ? std::chrono::nanoseconds::zero() : total / static_cast<std::int64_t>(count);
}

} // namespace hy
