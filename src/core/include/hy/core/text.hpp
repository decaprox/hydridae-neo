// Node box text: `metro 100 @autostart 1` (02-core §8).
#pragma once

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/value.hpp"

namespace hy {

/// Parsed contents of a node box.
struct BoxText
{
    std::string ty;
    std::vector<Value> args;
    Attrs attrs;
    friend bool operator==(const BoxText &, const BoxText &) = default;
};

struct TextError
{
    enum class Kind { Empty, UnterminatedString, EmptyAttr };
    Kind kind = Kind::Empty;
    /// "empty node text", "unterminated string", "attribute name expected after `@`".
    std::string message() const;
    friend bool operator==(const TextError &, const TextError &) = default;
};

/// One word: int64 (`str::parse::<i64>` rules) -> Int; a word starting with a digit, `-`, `+` or
/// `.` that parses fully as a finite double (`1.`, `.5`, `1e3`, `+2.5`) -> Float; `true`/`false` ->
/// Bool; otherwise Symbol (so `inf`, `nan`, `+` are symbols).
Value parse_atom(std::string_view word);

/// The first word is the node type (the `to_string` of its atom), then arguments, then
/// `@name values…` pairs: no values -> true, one -> it, several -> List. A repeated attribute: the
/// last wins.
std::expected<BoxText, TextError> parse_box(std::string_view text);

/// Inverse of parse_box up to whitespace.
std::string format_box(std::string_view ty, std::span<const Value> args, const Attrs &attrs);

/// A name for a node type that is safe as a file name, different for every type: `array.fft`
/// stays, `<=` becomes `op_lt_eq`, `lib/abs` becomes `lib__abs` (the files of examples/help/ and
/// examples/nodes/).
std::string node_file_name(std::string_view node);

/// Symbol argument at `i`, if there is one.
std::optional<Symbol> arg_symbol(std::span<const Value> args, std::size_t i);

} // namespace hy
