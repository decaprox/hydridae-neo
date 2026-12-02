#include "hy/io_serial/framing.hpp"

#include <algorithm>
#include <utility>

namespace hy::io_serial {

namespace {

constexpr std::uint8_t slip_end = 0xC0;
constexpr std::uint8_t slip_esc = 0xDB;
constexpr std::uint8_t slip_esc_end = 0xDC;
constexpr std::uint8_t slip_esc_esc = 0xDD;

} // namespace

std::optional<Framing> parse_framing(std::string_view s) noexcept
{
    if (s == "line")
        return Framing::Line;
    if (s == "slip")
        return Framing::Slip;
    if (s == "cobs")
        return Framing::Cobs;
    if (s == "raw")
        return Framing::Raw;
    return std::nullopt;
}

Bytes slip_encode(std::span<const std::uint8_t> data)
{
    Bytes out;
    out.reserve(data.size() + 2);
    out.push_back(slip_end);
    for (const std::uint8_t b : data) {
        if (b == slip_end) {
            out.push_back(slip_esc);
            out.push_back(slip_esc_end);
        } else if (b == slip_esc) {
            out.push_back(slip_esc);
            out.push_back(slip_esc_esc);
        } else {
            out.push_back(b);
        }
    }
    out.push_back(slip_end);
    return out;
}

Bytes cobs_encode(std::span<const std::uint8_t> data)
{
    Bytes out;
    out.reserve(data.size() + data.size() / 254 + 2);
    std::size_t code_at = out.size();
    out.push_back(0);
    std::uint8_t code = 1;
    for (const std::uint8_t b : data) {
        if (b == 0) {
            out[code_at] = code;
            code_at = out.size();
            out.push_back(0);
            code = 1;
        } else {
            out.push_back(b);
            ++code;
            if (code == 0xFF) {
                out[code_at] = code;
                code_at = out.size();
                out.push_back(0);
                code = 1;
            }
        }
    }
    out[code_at] = code;
    out.push_back(0);
    return out;
}

std::optional<Bytes> cobs_decode(std::span<const std::uint8_t> frame)
{
    Bytes out;
    out.reserve(frame.size());
    std::size_t i = 0;
    const std::size_t n = frame.size();
    while (i < n) {
        const std::size_t code = frame[i];
        // the last block may end exactly one past the frame (its zero is the delimiter)
        if (code == 0 || i + code > n + (i + code == n + 1 ? 1 : 0))
            return std::nullopt;
        const std::size_t end = std::min(i + code, n);
        out.insert(out.end(), frame.begin() + static_cast<std::ptrdiff_t>(i + 1),
                   frame.begin() + static_cast<std::ptrdiff_t>(end));
        i += code;
        if (code < 0xFF && i < n)
            out.push_back(0);
    }
    return out;
}

std::vector<Bytes> Deframer::push(std::span<const std::uint8_t> data)
{
    std::vector<Bytes> out;
    switch (framing_) {
    case Framing::Raw:
        if (!data.empty())
            out.emplace_back(data.begin(), data.end());
        break;
    case Framing::Line:
        for (const std::uint8_t b : data) {
            if (b == '\n') {
                Bytes line = std::exchange(buf_, {});
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                out.push_back(std::move(line));
            } else {
                buf_.push_back(b);
            }
        }
        break;
    case Framing::Slip:
        for (const std::uint8_t b : data) {
            if (!escaped_ && b == slip_end) {
                if (!buf_.empty())
                    out.push_back(std::exchange(buf_, {}));
            } else if (!escaped_ && b == slip_esc) {
                escaped_ = true;
            } else if (escaped_ && b == slip_esc_end) {
                buf_.push_back(slip_end);
                escaped_ = false;
            } else if (escaped_ && b == slip_esc_esc) {
                buf_.push_back(slip_esc);
                escaped_ = false;
            } else {
                buf_.push_back(b);
                escaped_ = false;
            }
        }
        break;
    case Framing::Cobs:
        for (const std::uint8_t b : data) {
            if (b == 0) {
                const Bytes frame = std::exchange(buf_, {});
                if (auto d = cobs_decode(frame))
                    out.push_back(std::move(*d));
            } else {
                buf_.push_back(b);
            }
        }
        break;
    }
    if (buf_.size() > (std::size_t{1} << 20))
        buf_.clear();
    return out;
}

} // namespace hy::io_serial
