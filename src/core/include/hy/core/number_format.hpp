// The four number formatters of 02-core §3. They are different on purpose: do not merge them.
// Normative table: docs/qt-rewrite/vectors/number-format.txt.
#pragma once

#include <optional>
#include <string>

namespace hy {

/// Rust `{}` for f64: plain decimal, never an exponent; integers without ".0".
std::string fmt_display(double x);

/// Rust `{:?}` for f64 (`Value::to_string` of Float/Quantity/array elements).
std::string fmt_debug(double x);

/// serde_json for f64 (patch files). nullopt for NaN and infinities: they cannot be stored in a
/// patch.
std::optional<std::string> fmt_json(double x);

/// serde_json for f32 (`pos`, `panel.pos/size`); thresholds differ from the f64 form.
std::optional<std::string> fmt_json(float x);

} // namespace hy
