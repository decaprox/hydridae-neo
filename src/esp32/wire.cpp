#include "hy/esp32/wire.hpp"

#include <bit>
#include <cstring>

namespace hy::esp32::wire {

namespace {

void put_varint(Bytes &out, std::uint32_t v)
{
    while (v >= 0x80) {
        out.push_back(static_cast<std::uint8_t>(v | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(v));
}

bool get_varint(std::span<const std::uint8_t> &in, std::uint32_t &v)
{
    v = 0;
    for (int i = 0; i < 5; ++i) {
        if (in.empty())
            return false;
        const std::uint8_t b = in.front();
        in = in.subspan(1);
        v |= static_cast<std::uint32_t>(b & 0x7F) << (7 * i);
        if (!(b & 0x80))
            return true;
    }
    return false;
}

void put_u32(Bytes &out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

std::uint32_t get_u32(std::span<const std::uint8_t> in)
{
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
        v |= static_cast<std::uint32_t>(in[static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

} // namespace

std::uint8_t crc8(std::span<const std::uint8_t> data) noexcept
{
    std::uint8_t crc = 0;
    for (const std::uint8_t b : data) {
        crc ^= b;
        for (int i = 0; i < 8; ++i)
            crc = static_cast<std::uint8_t>(crc & 0x80 ? (crc << 1) ^ 0x07 : crc << 1);
    }
    return crc;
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
            continue;
        }
        out.push_back(b);
        if (++code == 0xFF) {
            out[code_at] = code;
            code_at = out.size();
            out.push_back(0);
            code = 1;
        }
    }
    out[code_at] = code;
    return out;
}

std::optional<Bytes> cobs_decode(std::span<const std::uint8_t> frame)
{
    Bytes out;
    out.reserve(frame.size());
    std::size_t i = 0;
    while (i < frame.size()) {
        const std::uint8_t code = frame[i++];
        if (code == 0)
            return std::nullopt;
        for (std::uint8_t k = 1; k < code; ++k) {
            if (i >= frame.size())
                return std::nullopt;
            out.push_back(frame[i++]);
        }
        if (code != 0xFF && i < frame.size())
            out.push_back(0);
    }
    return out;
}

Bytes encode(const Message &m)
{
    Bytes raw{static_cast<std::uint8_t>(m.type)};
    switch (m.type) {
    case Type::Hello:
    case Type::Ping:
    case Type::Pong:
        break;
    case Type::Info:
        raw.push_back(m.info.version);
        put_u32(raw, m.info.hash);
        raw.push_back(m.info.channels);
        if (m.info.version >= 2) {
            put_u32(raw, m.info.boot);
            raw.push_back(m.info.reset);
        }
        break;
    case Type::Set:
    case Type::Values:
        for (const Sample &s : m.values) {
            raw.push_back(s.ch);
            put_varint(raw, s.raw);
        }
        break;
    case Type::Floats:
        for (const FSample &s : m.floats) {
            raw.push_back(s.ch);
            put_u32(raw, std::bit_cast<std::uint32_t>(s.value));
        }
        break;
    case Type::Text:
        raw.insert(raw.end(), m.text.begin(), m.text.end());
        break;
    }
    raw.push_back(crc8(raw));
    Bytes out;
    if (m.type == Type::Hello)
        out.push_back(0); // ends whatever was on the line before (the first frame after opening)
    const Bytes body = cobs_encode(raw);
    out.insert(out.end(), body.begin(), body.end());
    out.push_back(0);
    return out;
}

std::optional<Message> decode(std::span<const std::uint8_t> frame)
{
    auto raw = cobs_decode(frame);
    if (!raw || raw->size() < 2 || raw->size() > max_frame)
        return std::nullopt;
    const std::span<const std::uint8_t> all(*raw);
    if (crc8(all.first(all.size() - 1)) != all.back())
        return std::nullopt;
    Message m;
    m.type = static_cast<Type>(all[0]);
    std::span<const std::uint8_t> body = all.subspan(1, all.size() - 2);
    switch (m.type) {
    case Type::Hello:
    case Type::Ping:
    case Type::Pong:
        return body.empty() ? std::optional(m) : std::nullopt;
    case Type::Info:
        // version 1 (6 bytes) still decodes: the node then says "another firmware"
        if (body.size() != 6 && body.size() != 11)
            return std::nullopt;
        m.info.version = body[0];
        m.info.hash = get_u32(body.subspan(1));
        m.info.channels = body[5];
        if (body.size() == 11) {
            m.info.boot = get_u32(body.subspan(6));
            m.info.reset = body[10];
        }
        return m;
    case Type::Set:
    case Type::Values:
        while (!body.empty()) {
            Sample s;
            s.ch = body.front();
            body = body.subspan(1);
            if (!get_varint(body, s.raw))
                return std::nullopt;
            m.values.push_back(s);
        }
        return m;
    case Type::Floats:
        if (body.size() % 5)
            return std::nullopt;
        for (std::size_t i = 0; i < body.size(); i += 5)
            m.floats.push_back({body[i], std::bit_cast<float>(get_u32(body.subspan(i + 1)))});
        return m;
    case Type::Text:
        m.text.assign(body.begin(), body.end());
        return m;
    }
    return std::nullopt; // an unknown type
}

std::string_view reset_name(std::uint8_t reason) noexcept
{
    switch (static_cast<ResetReason>(reason)) {
    case ResetReason::PowerOn:
        return "power on";
    case ResetReason::External:
        return "reset pin";
    case ResetReason::Software:
        return "software";
    case ResetReason::Panic:
        return "crash";
    case ResetReason::Watchdog:
        return "watchdog";
    case ResetReason::DeepSleep:
        return "deep sleep";
    case ResetReason::Brownout:
        return "brownout";
    case ResetReason::Unknown:
        break;
    }
    return "unknown";
}

std::vector<Bytes> Deframer::push(std::span<const std::uint8_t> data)
{
    std::vector<Bytes> out;
    for (const std::uint8_t b : data) {
        if (b == 0) {
            if (!overflow_ && !buf_.empty())
                out.push_back(std::move(buf_));
            buf_.clear();
            overflow_ = false;
            continue;
        }
        if (overflow_)
            continue;
        buf_.push_back(b);
        if (buf_.size() > max_frame + max_frame / 254 + 2) {
            buf_.clear();
            overflow_ = true;
        }
    }
    return out;
}

} // namespace hy::esp32::wire
