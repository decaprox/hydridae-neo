// HTTP and WebSocket bodies (07 §4), as rust:crates/hy-io-net: JSON becomes values (strings as
// symbols), other UTF-8 a string, anything else bytes; outgoing symbols, strings and bytes as is,
// everything else as JSON.
#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "hy/core/value.hpp"

namespace hy::io_net {

using Bytes = std::vector<std::uint8_t>;

Value decode_body(std::span<const std::uint8_t> bytes);

/// The bytes and whether they are JSON.
struct Body
{
    Bytes bytes;
    bool json = false;
    friend bool operator==(const Body &, const Body &) = default;
};
std::expected<Body, std::string> encode_body(const Value &v);

bool valid_utf8(std::span<const std::uint8_t> s) noexcept;

} // namespace hy::io_net
