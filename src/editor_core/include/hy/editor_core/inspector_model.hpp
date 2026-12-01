// What the inspector shows and does, without widgets (06-editor §9). Qt-free.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "hy/core/value.hpp"
#include "hy/protocol/messages.hpp"

namespace hy::editor {

/// A value typed in a "send" field: empty -> Bang; "text" in quotes -> String; one word -> its atom
/// (an integer, a float, true/false or a symbol); several words -> a List of atoms.
Value parse_value(const std::string &text);

/// Node types that have a code field.
bool has_code(const std::string &type) noexcept;

/// The code of a node as text: the `code` attribute (a list of lines or a string), or the
/// arguments of an `expr`/`formula` joined with spaces.
std::string code_text(const protocol::NodeView &n);

/// The `code` attribute value for a text: a list of lines (what `py` and `formula` expect).
Value code_value(const std::string &text);

/// The outlets to watch for the live values shown in the inspector: those of the only selected
/// node.
std::vector<PortRef> watched_outlets(const protocol::Snapshot &snap,
                                     const std::vector<NodeId> &selection);

/// The order a connection takes after "earlier"/"later" among its outlet's connections (clamped).
std::size_t reorder_index(std::size_t current, std::size_t total, bool later) noexcept;

} // namespace hy::editor
