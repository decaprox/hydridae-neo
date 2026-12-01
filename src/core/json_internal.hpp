// Not installed: the one place where nlohmann types meet hy::core (02-core §4, §7.3).
#pragma once

#include <expected>
#include <nlohmann/json.hpp>

#include "hy/core/json.hpp"

namespace hy {

/// Same mapping as value_from_json_text, for an already parsed node. `depth` is the nesting level
/// of `j` (limit 128).
std::expected<Value, JsonError> value_from_nlohmann(const nlohmann::json &j, int depth = 0);

} // namespace hy
