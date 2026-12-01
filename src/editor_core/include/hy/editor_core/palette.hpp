// The object palette: search and grouping (06-editor §8). Qt-free.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/ports.hpp"

namespace hy::editor {

/// The rank of one query word against a node type (smaller is better); nullopt: no match.
///   0 the name equals the word   1 the name starts with it   2 an alias starts with it
///   3 the name contains it       4 an alias contains it      5 the category starts with it
///   6 the description contains it
std::optional<int> word_rank(const NodeDoc &doc, std::string_view word);

/// Types matching every word of `query` (split on spaces; case does not matter), best first: by
/// the sum of the ranks, then by name. An empty query matches everything, sorted by name.
std::vector<const NodeDoc *> search(const std::vector<NodeDoc> &types, std::string_view query);

/// The categories in display order: `ui, flow, math, time, store, array` first, then the rest
/// alphabetically.
std::vector<std::string> category_order(const std::vector<NodeDoc> &types);

/// The position of a click to add an object: the middle-ish of the visible area
/// (`0.4 w, 0.35 h` in screen terms, converted by the caller) shifted by `(18 k, 26 k)` with
/// `k = added % 8`.
struct Shift
{
    float dx = 0, dy = 0;
};
Shift add_shift(std::size_t added) noexcept;

} // namespace hy::editor
