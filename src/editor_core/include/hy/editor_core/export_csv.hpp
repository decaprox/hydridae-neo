// A chart's data as a CSV file (X-37; owner, 2026-12-04). Qt-free.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "hy/core/value.hpp"

namespace hy::editor {

/// `data` as `ExportData` gives it for a chart: a list of series, each `[times, values]` (arrays;
/// times in the engine's logical seconds).
///
/// With `wall_base_ns` (the wall-clock time of logical 0): a row per moment, `timestamp` (ISO 8601,
/// local time with its offset, milliseconds), `t` (seconds from the first sample), then a column
/// per series; a series without a sample at that moment leaves its cell empty. Without: a column
/// per series and its values one under the other, no time.
std::string chart_csv(const Value &data, std::optional<std::int64_t> wall_base_ns);

} // namespace hy::editor
