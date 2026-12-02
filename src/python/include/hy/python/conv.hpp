// Value <-> Python (07 §1.4). Under the GIL. Arrays and images go to NumPy without a copy: the
// ndarray borrows the buffer and keeps the Value's shared buffer alive (a capsule), read-only.
#pragma once

#include <expected>
#include <optional>
#include <string>

#include "hy/core/value.hpp"
#include "hy/python/runtime.hpp"

namespace hy::python {

py::object to_py(const Value &v);

/// nullopt for None ("nothing"); an error text for what has no Value.
std::expected<std::optional<Value>, std::string> from_py(const py::handle &o);

} // namespace hy::python
