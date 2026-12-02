// Stream framing for serial lines (07 §4): lines, SLIP (RFC 1055), COBS, raw chunks. Qt-free.
// Port of rust:crates/hy-io-serial/src/framing.rs.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace hy::io_serial {

using Bytes = std::vector<std::uint8_t>;

enum class Framing { Line, Slip, Cobs, Raw };

/// "line" "slip" "cobs" "raw".
std::optional<Framing> parse_framing(std::string_view s) noexcept;

Bytes slip_encode(std::span<const std::uint8_t> data);
Bytes cobs_encode(std::span<const std::uint8_t> data);
/// One COBS frame without its trailing zero; nullopt if malformed.
std::optional<Bytes> cobs_decode(std::span<const std::uint8_t> frame);

/// Splits an incoming byte stream into frames.
class Deframer
{
public:
    explicit Deframer(Framing f) noexcept
        : framing_(f)
    {}
    /// Feeds bytes; returns the complete frames (lines without `\r\n`). A peer that never sends a
    /// delimiter cannot grow the buffer past 1 MiB (it is dropped).
    std::vector<Bytes> push(std::span<const std::uint8_t> data);

private:
    Framing framing_;
    Bytes buf_;
    bool escaped_ = false;
};

} // namespace hy::io_serial
