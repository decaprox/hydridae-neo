// Small helpers shared by the node implementations (not installed).
#pragma once

#include <optional>
#include <string>

#include "hy/core/value.hpp"

namespace hy::nodes_std {

/// Rust `Value::to_i64_lossy() -> Option<i64>`: only numbers convert.
inline std::optional<std::int64_t> to_i64(const Value &v)
{
    return v.is_number() ? std::optional(v.to_i64_lossy()) : std::nullopt;
}

/// A text with a Value in backquotes, like the Rust `format!("… `{v}`")`.
inline std::string quoted(const Value &v)
{
    return "`" + to_string(v) + "`";
}

} // namespace hy::nodes_std
