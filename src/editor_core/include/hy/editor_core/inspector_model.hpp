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

/// One attribute row of the inspector: the attributes set on the node and those its type
/// documents (`[@name default]` in the syntax, `@name` in the description).
struct AttrRow
{
    std::string name;
    std::string text; // the value as it is edited (round-trips through `attr_value`); "" unset
    std::string hint; // the documented default ("" none)
    bool set = false;
};

/// The attributes the type documents, in the order of the doc, with their defaults.
std::vector<std::pair<std::string, std::string>> doc_attrs(const NodeDoc &doc);

/// The rows of the attributes section: documented ones first (doc order), then the other set ones
/// by name. Attributes with a field of their own are left out (`code` of code nodes; `text` and
/// `tone` of a note).
std::vector<AttrRow> attr_rows(const protocol::NodeView &n, const NodeDoc *doc);

/// A value as typed in an attribute field: a string goes in quotes, so that `attr_value` gives it
/// back.
std::string attr_text(const Value &v);

/// The value for a typed attribute text; nullopt for an empty field (the attribute is removed).
std::optional<Value> attr_value(const std::string &text);

/// Whether `name` can be an attribute name (`[A-Za-z_][A-Za-z0-9_.-]*`).
bool valid_attr_name(const std::string &name) noexcept;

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
