#include "hy/cv/frame.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace hy::cv {

std::optional<Rect> Rect::from_value(const Value &v)
{
    const ListPtr *l = v.get_if<ListPtr>();
    if (!l || !*l || (*l)->size() != 4)
        return std::nullopt;
    std::size_t n[4];
    for (int i = 0; i < 4; ++i) {
        const auto x = (**l)[static_cast<std::size_t>(i)].as_f64();
        if (!x)
            return std::nullopt;
        n[i] = static_cast<std::size_t>(std::round(std::max(*x, 0.0)));
    }
    return Rect{n[0], n[1], n[2], n[3]};
}

Rect Rect::clip(std::size_t width, std::size_t height) const
{
    const std::size_t cx = std::min(x, width), cy = std::min(y, height);
    return Rect{cx, cy, std::min(w, width - cx), std::min(h, height - cy)};
}

std::expected<Frame, std::string> Frame::from_image(const Image &img)
{
    const std::size_t w = img.width, h = img.height, stride = img.stride;
    const std::vector<std::uint8_t> empty;
    const std::vector<std::uint8_t> &d = img.data ? *img.data : empty;
    const auto row = [&](std::size_t y, std::size_t len) -> const std::uint8_t * {
        if (y * stride + len > d.size())
            return nullptr;
        return d.data() + y * stride;
    };
    Frame f;
    switch (img.format) {
    case PixelFormat::Bgr8:
    case PixelFormat::Gray8: {
        const std::size_t ch = img.format == PixelFormat::Bgr8 ? 3 : 1;
        f = Frame(w, h, ch);
        for (std::size_t y = 0; y < h; ++y) {
            const auto *r = row(y, w * ch);
            if (!r)
                return std::unexpected("image data too short");
            std::memcpy(f.data.data() + y * w * ch, r, w * ch);
        }
        break;
    }
    case PixelFormat::Rgb8:
    case PixelFormat::Rgba8: {
        const std::size_t src = img.format == PixelFormat::Rgb8 ? 3 : 4;
        f = Frame(w, h, 3);
        for (std::size_t y = 0; y < h; ++y) {
            const auto *r = row(y, w * src);
            if (!r)
                return std::unexpected("image data too short");
            for (std::size_t x = 0; x < w; ++x) {
                const std::size_t s = x * src, o = (y * w + x) * 3;
                f.data[o] = r[s + 2];
                f.data[o + 1] = r[s + 1];
                f.data[o + 2] = r[s];
            }
        }
        break;
    }
    case PixelFormat::Gray16: {
        f = Frame(w, h, 1);
        for (std::size_t y = 0; y < h; ++y) {
            const auto *r = row(y, w * 2);
            if (!r)
                return std::unexpected("image data too short");
            for (std::size_t x = 0; x < w; ++x)
                f.data[y * w + x] = r[x * 2 + 1]; // the high byte (little endian)
        }
        break;
    }
    case PixelFormat::F32: {
        f = Frame(w, h, 1);
        for (std::size_t y = 0; y < h; ++y) {
            const auto *r = row(y, w * 4);
            if (!r)
                return std::unexpected("image data too short");
            for (std::size_t x = 0; x < w; ++x) {
                std::uint32_t bits = 0;
                std::memcpy(&bits, r + x * 4, 4);
                const float v = std::bit_cast<float>(bits);
                f.data[y * w + x] =
                    static_cast<std::uint8_t>(std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f));
            }
        }
        break;
    }
    }
    return f;
}

Image Frame::into_image(Timestamp timestamp, std::uint64_t frame) &&
{
    Image img;
    img.width = static_cast<std::uint32_t>(w);
    img.height = static_cast<std::uint32_t>(h);
    img.stride = static_cast<std::uint32_t>(w * ch);
    img.format = ch == 3 ? PixelFormat::Bgr8 : PixelFormat::Gray8;
    img.timestamp = timestamp;
    img.frame = frame;
    img.data = std::make_shared<const std::vector<std::uint8_t>>(std::move(data));
    return img;
}

Value Frame::into_value(Timestamp timestamp, std::uint64_t frame) &&
{
    return Value::image(std::move(*this).into_image(timestamp, frame));
}

std::uint8_t Frame::luma(std::size_t x, std::size_t y) const noexcept
{
    const std::size_t i = (y * w + x) * ch;
    if (ch == 1)
        return data[i];
    const std::uint32_t b = data[i], g = data[i + 1], r = data[i + 2];
    return static_cast<std::uint8_t>(
        std::min<std::uint32_t>((299 * r + 587 * g + 114 * b + 500) / 1000, 255));
}

Frame Frame::gray() const
{
    if (ch == 1)
        return *this;
    Frame g(w, h, 1);
    for (std::size_t y = 0; y < h; ++y)
        for (std::size_t x = 0; x < w; ++x)
            g.data[y * w + x] = luma(x, y);
    return g;
}

Frame Frame::resize(std::size_t nw, std::size_t nh) const
{
    Frame out(std::max<std::size_t>(nw, 1), std::max<std::size_t>(nh, 1), ch);
    if (w == 0 || h == 0)
        return out;
    const float sx = static_cast<float>(w) / static_cast<float>(out.w);
    const float sy = static_cast<float>(h) / static_cast<float>(out.h);
    for (std::size_t y = 0; y < out.h; ++y) {
        const float fy = std::max((static_cast<float>(y) + 0.5f) * sy - 0.5f, 0.0f);
        const std::size_t y0 = std::min(static_cast<std::size_t>(fy), h - 1);
        const std::size_t y1 = std::min(y0 + 1, h - 1);
        const float ty = fy - static_cast<float>(y0);
        for (std::size_t x = 0; x < out.w; ++x) {
            const float fx = std::max((static_cast<float>(x) + 0.5f) * sx - 0.5f, 0.0f);
            const std::size_t x0 = std::min(static_cast<std::size_t>(fx), w - 1);
            const std::size_t x1 = std::min(x0 + 1, w - 1);
            const float tx = fx - static_cast<float>(x0);
            for (std::size_t c = 0; c < ch; ++c) {
                const auto p = [&](std::size_t xx, std::size_t yy) {
                    return static_cast<float>(data[(yy * w + xx) * ch + c]);
                };
                const float top = p(x0, y0) + (p(x1, y0) - p(x0, y0)) * tx;
                const float bot = p(x0, y1) + (p(x1, y1) - p(x0, y1)) * tx;
                out.data[(y * out.w + x) * ch + c] = static_cast<std::uint8_t>(
                    std::clamp(std::round(top + (bot - top) * ty), 0.0f, 255.0f));
            }
        }
    }
    return out;
}

Frame Frame::crop(Rect r) const
{
    r = r.clip(w, h);
    Frame out(r.w, r.h, ch);
    for (std::size_t y = 0; y < r.h; ++y)
        std::memcpy(out.data.data() + y * r.w * ch, data.data() + ((r.y + y) * w + r.x) * ch,
                    r.w * ch);
    return out;
}

Frame Frame::to_rgb(std::size_t max_w) const
{
    const Frame f =
        w > max_w && max_w > 0 ? resize(max_w, std::max<std::size_t>(h * max_w / w, 1)) : *this;
    Frame rgb(f.w, f.h, 3);
    for (std::size_t i = 0; i < f.w * f.h; ++i) {
        if (f.ch == 1) {
            rgb.data[i * 3] = rgb.data[i * 3 + 1] = rgb.data[i * 3 + 2] = f.data[i];
        } else {
            rgb.data[i * 3] = f.data[i * 3 + 2];
            rgb.data[i * 3 + 1] = f.data[i * 3 + 1];
            rgb.data[i * 3 + 2] = f.data[i * 3];
        }
    }
    return rgb;
}

} // namespace hy::cv
