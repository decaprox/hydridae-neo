// A packed frame for image operations (07 §6.2): Bgr8 (3 channels) or Gray8 (1), rows without
// padding. Port of rust:crates/hy-cv/src/frame.rs (the numeric definitions are normative).
#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "hy/core/value.hpp"

namespace hy::cv {

struct Rect
{
    std::size_t x = 0, y = 0, w = 0, h = 0;
    friend bool operator==(const Rect &, const Rect &) = default;

    /// A list of four numbers (negative -> 0, rounded).
    static std::optional<Rect> from_value(const Value &v);
    Rect clip(std::size_t width, std::size_t height) const;
};

struct Frame
{
    std::size_t w = 0, h = 0, ch = 3;
    std::vector<std::uint8_t> data;

    Frame() = default;
    Frame(std::size_t w_, std::size_t h_, std::size_t ch_)
        : w(w_)
        , h(h_)
        , ch(ch_)
        , data(w_ * h_ * ch_, 0)
    {}
    friend bool operator==(const Frame &, const Frame &) = default;

    /// Rgb/Rgba -> Bgr by swapping, Gray16 -> high byte, F32 -> scaled to 8 bits.
    static std::expected<Frame, std::string> from_image(const Image &img);
    Image into_image(Timestamp timestamp, std::uint64_t frame) &&;
    Value into_value(Timestamp timestamp, std::uint64_t frame) &&;

    /// (299 R + 587 G + 114 B + 500) / 1000.
    std::uint8_t luma(std::size_t x, std::size_t y) const noexcept;
    Frame gray() const;
    /// Bilinear, pixel centres aligned.
    Frame resize(std::size_t w, std::size_t h) const;
    Frame crop(Rect r) const;
    /// For JPEG: at most `max_w` wide, RGB order, gray tripled.
    Frame to_rgb(std::size_t max_w) const;
};

} // namespace hy::cv
