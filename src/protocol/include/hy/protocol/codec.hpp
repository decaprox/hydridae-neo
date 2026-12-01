// Postcard codec of the protocol messages (04-protocol-server §2). Hand-written, no code
// generation. The decoder rejects, without crashing: reads past the end, a variant number out of
// range, invalid UTF-8, a varint overflow, a length larger than the remaining bytes, a nesting
// deeper than 128 levels and trailing bytes after the message.
#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "hy/protocol/messages.hpp"

namespace hy::protocol {

struct DecodeError
{
    std::string message;
    /// `protocol decode error: {message}`.
    std::string to_string() const { return "protocol decode error: " + message; }
    friend bool operator==(const DecodeError &, const DecodeError &) = default;
};

std::vector<std::uint8_t> encode(const ClientMsg &m);
std::vector<std::uint8_t> encode(const ServerMsg &m);
std::vector<std::uint8_t> encode(const Value &v);

std::expected<ClientMsg, DecodeError> decode_client(std::span<const std::uint8_t> bytes);
std::expected<ServerMsg, DecodeError> decode_server(std::span<const std::uint8_t> bytes);
std::expected<Value, DecodeError> decode_value(std::span<const std::uint8_t> bytes);

} // namespace hy::protocol
