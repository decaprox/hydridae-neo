// JSON <-> Value for "light" values (02-core §4) and the JSON writer primitives that the patch
// writer (02 §7.2) builds on. nlohmann/json is used for parsing only; writing is our own, because
// number formatting and layout must match serde_json byte for byte.
#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "hy/core/value.hpp"

namespace hy {

struct JsonError
{
    std::string message;
    friend bool operator==(const JsonError &, const JsonError &) = default;
};

/// Parses one JSON document (any whitespace allowed) into a Value:
/// null -> Bang, bool, an integer literal that fits int64 -> Int, any other number -> Float,
/// string -> Symbol (patch strings are atoms), array -> List, object -> Dict.
/// `1` and `1.0` stay different. Rejects NaN/Infinity, numbers that overflow double, invalid UTF-8
/// and nesting deeper than 128 (like serde_json).
std::expected<Value, JsonError> value_from_json_text(std::string_view text);

struct JsonStyle
{
    /// serde_json `to_string_pretty` layout (2 spaces, one element per line) instead of compact.
    bool pretty = false;
    /// Nesting depth the value starts at (pretty only): lets the patch writer embed `args`/`attrs`.
    int depth = 0;
};

/// Appends `v` as JSON to `out`. Symbol and String become JSON strings, Dict keys follow Symbol
/// order. Error: non-finite Float (`value of type `non-finite float` cannot be stored in a patch`)
/// or a type that is not light (`value of type `<type_name>` cannot be stored in a patch`).
/// On error `out` is left as it was.
std::expected<void, JsonError> write_json(const Value &v, std::string &out, JsonStyle style = {});

/// Convenience over write_json.
std::expected<std::string, JsonError> value_to_json_text(const Value &v, JsonStyle style = {});

/// Appends `s` as a JSON string literal: `"` `\` and bytes < 0x20 are escaped (`\b \f \n \r \t`,
/// the rest as `\u00xx`, lowercase hex); everything else, including non-ASCII and DEL, as is.
void write_json_string(std::string &out, std::string_view s);

} // namespace hy
