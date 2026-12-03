// The image operations of rust:crates/hy-cv/src/ops.rs (07 §6.2: the numeric definitions).
#pragma once

#include <array>
#include <tuple>

#include "hy/cv/frame.hpp"

namespace hy::cv {

Frame threshold(const Frame &f, double level, bool invert);
/// Separable box filter, window [i-r, i+r] cut at the borders, integer mean.
Frame blur(const Frame &f, std::size_t r);
/// Sobel magnitude on the gray copy, min(sqrt, 255); borders 0.
Frame edges(const Frame &f);
/// (channel means, min, max, mean luma) in `r` (whole frame by default).
std::tuple<std::vector<double>, std::uint8_t, std::uint8_t, double> stats(const Frame &f,
                                                                          std::optional<Rect> r);
Frame draw(const Frame &f, const std::vector<Rect> &rects, std::array<std::uint8_t, 3> bgr,
           std::size_t thickness);
/// red green blue yellow white (BGR); anything else is red.
std::array<std::uint8_t, 3> color(std::string_view name);

} // namespace hy::cv
