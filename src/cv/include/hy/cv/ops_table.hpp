// The cv.* nodes generated from the table of operations (ADR-0013).
#pragma once

#include "hy/engine/node.hpp"

namespace hy::cv {

/// Registers every row of the table; returns how many.
std::size_t register_table(Registry &registry);

} // namespace hy::cv
