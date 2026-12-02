// OSC 1.0 codec (07 §4): messages and bundles, Qt-free. Values follow
// rust:crates/hy-io-osc/src/lib.rs (rosc): a message is the list `/address arg…` with the address
// as a symbol; strings arrive as symbols; bundles are flattened with their time tags.
#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "hy/core/timestamp.hpp"
#include "hy/core/value.hpp"

namespace hy::io_osc {

using Bytes = std::vector<std::uint8_t>;

/// An OSC time tag: seconds since 1900 and a binary fraction.
struct TimeTag
{
    std::uint32_t seconds = 0;
    std::uint32_t fraction = 1; // (0, 1) = "immediately"
};

/// Time tag -> wall clock; nullopt for "immediately".
std::optional<Timestamp> timetag_to_wall(TimeTag t) noexcept;
TimeTag wall_to_timetag(Timestamp t) noexcept;

/// `(time of the enclosing bundle, /address arg…)` for every message of a datagram, in order.
std::expected<std::vector<std::pair<std::optional<Timestamp>, Value>>, std::string>
decode_timed(std::span<const std::uint8_t> datagram);

/// The messages of a datagram, time tags ignored.
std::expected<std::vector<Value>, std::string> decode(std::span<const std::uint8_t> datagram);

/// Encodes `/address arg…` (a list) or a bare address symbol as one message.
std::expected<Bytes, std::string> encode(const Value &message);

/// A bundle of already encoded elements (messages or bundles).
Bytes encode_bundle(TimeTag t, std::span<const Bytes> elements);

} // namespace hy::io_osc
