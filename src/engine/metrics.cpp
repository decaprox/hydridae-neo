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

namespace {

std::string pad(std::string s, std::size_t width, bool right_align)
{
    // width counts characters; µ is two bytes in UTF-8
    std::size_t chars = 0;
    for (const char c : s)
        chars += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    if (chars >= width)
        return s;
    const std::string fill(width - chars, ' ');
    return right_align ? fill + s : s + fill;
}

} // namespace

std::string duration_debug(std::chrono::nanoseconds d)
{
    const auto total = static_cast<std::uint64_t>(d.count() < 0 ? 0 : d.count());
    std::uint64_t unit = 1;
    const char *suffix = "ns";
    if (total >= 1'000'000'000) {
        unit = 1'000'000'000;
        suffix = "s";
    } else if (total >= 1'000'000) {
        unit = 1'000'000;
        suffix = "ms";
    } else if (total >= 1'000) {
        unit = 1'000;
        suffix = "\xc2\xb5s";
    }
    std::string out = std::to_string(total / unit);
    std::uint64_t frac = total % unit;
    if (frac != 0) {
        std::string digits = std::to_string(frac);
        std::size_t width = 0;
        for (std::uint64_t u = unit; u > 1; u /= 10)
            ++width;
        digits.insert(0, width - digits.size(), '0');
        while (digits.back() == '0')
            digits.pop_back();
        out += '.' + digits;
    }
    return out + suffix;
}

std::string to_string(const Metrics &m)
{
    std::string s = "cascades: " + std::to_string(m.cascades) +
                    ", deliveries: " + std::to_string(m.deliveries) +
                    ", aborted: " + std::to_string(m.aborted_cascades) +
                    ", max stack: " + std::to_string(m.max_stack) + "\n";
    const Jitter &j = m.lateness;
    s += "timed events: " + std::to_string(j.count) + ", lateness mean " +
         duration_debug(j.mean()) + ", max " + duration_debug(j.max) + "\n";
    std::chrono::nanoseconds lower{0};
    for (std::size_t i = 0; i < j.buckets.size(); ++i) {
        s += "  " + pad(duration_debug(lower), 8, true);
        if (i < jitter_buckets.size()) {
            s += " ..= " + pad(duration_debug(jitter_buckets[i]), 8, false) + " ";
            lower = jitter_buckets[i];
        } else {
            s += " ..           ";
        }
        s += std::to_string(j.buckets[i]) + "\n";
    }
    return s;
}

} // namespace hy
