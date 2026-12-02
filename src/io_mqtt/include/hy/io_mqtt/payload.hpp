// MQTT payloads <-> values (07 §4), as rust:crates/hy-io-mqtt: valid JSON becomes values (strings
// as symbols), other UTF-8 a string, anything else bytes; outgoing text as is, numbers, bools,
// lists and dicts as JSON, bang empty, a quantity its number.
#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "hy/core/value.hpp"

namespace hy::io_mqtt {

Value decode(std::span<const std::uint8_t> payload);
std::expected<std::vector<std::uint8_t>, std::string> encode(const Value &v);

/// Whether `topic` matches the subscription `filter` (`+` one level, `#` the rest).
bool topic_matches(std::string_view filter, std::string_view topic);

} // namespace hy::io_mqtt
