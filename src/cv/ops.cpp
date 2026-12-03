#include "hy/cv/ops.hpp"

#include <algorithm>
#include <cmath>

namespace hy::cv {

Frame threshold(const Frame &f, double level, bool invert)
{
    Frame g = f.gray();
    for (auto &p : g.data) {
        const bool on = static_cast<double>(p) >= level;
        p = on != invert ? 255 : 0;
    }
    return g;
}

Frame blur(const Frame &f, std::size_t r)
{
    if (r == 0)
        return f;
    const auto pass = [r](const Frame &src, bool horizontal) {
        Frame out(src.w, src.h, src.ch);
        const std::size_t len = horizontal ? src.w : src.h, lines = horizontal ? src.h : src.w;
        for (std::size_t line = 0; line < lines; ++line)
            for (std::size_t c = 0; c < src.ch; ++c) {
                const auto at = [&](std::size_t i) {
                    const std::size_t x = horizontal ? i : line, y = horizontal ? line : i;
                    return (y * src.w + x) * src.ch + c;
                };
                for (std::size_t i = 0; i < len; ++i) {
                    const std::size_t a = i >= r ? i - r : 0, b = std::min(i + r, len - 1);
                    std::uint32_t sum = 0;
                    for (std::size_t k = a; k <= b; ++k)
                        sum += src.data[at(k)];
                    out.data[at(i)] = static_cast<std::uint8_t>(
                        std::min<std::uint32_t>(sum / static_cast<std::uint32_t>(b - a + 1), 255));
                }
            }
        return out;
    };
    return pass(pass(f, true), false);
}

Frame edges(const Frame &f)
{
    const Frame g = f.gray();
    Frame out(g.w, g.h, 1);
    if (g.w < 3 || g.h < 3)
        return out;
    const auto p = [&g](std::size_t x, std::size_t y) {
        return static_cast<int>(g.data[y * g.w + x]);
    };
    for (std::size_t y = 1; y + 1 < g.h; ++y)
        for (std::size_t x = 1; x + 1 < g.w; ++x) {
            const int gx = -p(x - 1, y - 1) - 2 * p(x - 1, y) - p(x - 1, y + 1) + p(x + 1, y - 1) +
                           2 * p(x + 1, y) + p(x + 1, y + 1);
            const int gy = -p(x - 1, y - 1) - 2 * p(x, y - 1) - p(x + 1, y - 1) + p(x - 1, y + 1) +
                           2 * p(x, y + 1) + p(x + 1, y + 1);
            out.data[y * g.w + x] = static_cast<std::uint8_t>(
                std::min(std::sqrt(static_cast<float>(gx * gx + gy * gy)), 255.0f));
        }
    return out;
}

std::tuple<std::vector<double>, std::uint8_t, std::uint8_t, double> stats(const Frame &f,
                                                                          std::optional<Rect> r)
{
    const Rect roi = r.value_or(Rect{0, 0, f.w, f.h}).clip(f.w, f.h);
    std::vector<std::uint64_t> sums(f.ch, 0);
    std::uint8_t lo = 255, hi = 0;
    std::uint64_t luma = 0;
    for (std::size_t y = roi.y; y < roi.y + roi.h; ++y)
        for (std::size_t x = roi.x; x < roi.x + roi.w; ++x) {
            const std::size_t i = (y * f.w + x) * f.ch;
            for (std::size_t c = 0; c < f.ch; ++c) {
                const std::uint8_t px = f.data[i + c];
                sums[c] += px;
                lo = std::min(lo, px);
                hi = std::max(hi, px);
            }
            luma += f.luma(x, y);
        }
    const double n = static_cast<double>(std::max<std::size_t>(roi.w * roi.h, 1));
    std::vector<double> means;
    for (const std::uint64_t s : sums)
        means.push_back(static_cast<double>(s) / n);
    return {means, lo, hi, static_cast<double>(luma) / n};
}

std::array<std::uint8_t, 3> color(std::string_view name)
{
    if (name == "green")
        return {0, 220, 0};
    if (name == "blue")
        return {255, 80, 0};
    if (name == "yellow")
        return {0, 220, 255};
    if (name == "white")
        return {255, 255, 255};
    return {0, 0, 255}; // red (BGR)
}

Frame draw(const Frame &f, const std::vector<Rect> &rects, std::array<std::uint8_t, 3> bgr,
           std::size_t t)
{
    Frame out(f.w, f.h, 3);
    if (f.ch == 3)
        out = f;
    else
        for (std::size_t i = 0; i < f.data.size(); ++i)
            out.data[i * 3] = out.data[i * 3 + 1] = out.data[i * 3 + 2] = f.data[i];
    for (Rect r : rects) {
        r = r.clip(out.w, out.h);
        for (std::size_t y = r.y; y < r.y + r.h; ++y)
            for (std::size_t x = r.x; x < r.x + r.w; ++x) {
                const bool edge =
                    x < r.x + t || x + t >= r.x + r.w || y < r.y + t || y + t >= r.y + r.h;
                if (edge)
                    std::copy(bgr.begin(), bgr.end(),
                              out.data.begin() + static_cast<std::ptrdiff_t>((y * out.w + x) * 3));
            }
    }
    return out;
}

} // namespace hy::cv
