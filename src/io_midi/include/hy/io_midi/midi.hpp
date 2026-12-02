// MIDI messages as pure functions (07 §4), RtMidi-free: what `midiout` sends and how `midiparse`
// splits. Texts and ranges follow rust:crates/hy-io-midi/src/lib.rs.
#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "hy/core/value.hpp"

namespace hy::io_midi {

using Bytes = std::vector<std::uint8_t>;

/// A raw byte list, or `note p v [ch]`, `off p [v] [ch]`, `cc n v [ch]`, `pgm n [ch]`,
/// `bend v [ch]` (channels 1..16, bend -8192..8191).
std::expected<Bytes, std::string> encode(const Value &v);

/// The outlet of `midiparse` a message goes to and what it carries; nullopt when `v` is not a
/// MIDI message (the error text is then `expected MIDI bytes, got `…``).
struct Parsed
{
    std::size_t outlet = 6;
    Value value;
};
std::expected<Parsed, std::string> parse(const Value &v);

/// The first port whose name contains `want` (case-insensitive); without `want`, the first port
/// that is not "Midi Through" (or the first at all). Returns the index.
std::optional<std::size_t> pick(const std::vector<std::string> &names,
                                const std::optional<std::string> &want);

} // namespace hy::io_midi
