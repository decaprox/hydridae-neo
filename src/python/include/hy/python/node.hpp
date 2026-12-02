// The `py` node and the nodes of `.py` libraries (07 §1.3).
#pragma once

#include <expected>
#include <memory>
#include <string>

#include "hy/engine/node.hpp"
#include "hy/python/runtime.hpp"

namespace hy::python {

/// A Python object whose last reference may be dropped on any thread: the deleter takes the GIL.
using PyRef = std::shared_ptr<py::object>;
PyRef hold(py::object o);

/// The code of a `py` node: attribute `code` (a list of lines or a string), else the default.
std::string code_of(const Attrs &attrs);

/// Registers `py`.
void register_nodes(Registry &registry);

/// A node of the class `cls` (a library class with `_hy_meta`).
std::expected<Instance, std::string>
create_class_node(const PyRef &cls, std::span<const Value> args, const Attrs &attrs);

} // namespace hy::python
