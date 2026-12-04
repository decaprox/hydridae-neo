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

/// The widget kinds in icon order (06 §7): input, indicators, charts. Every kind the engine hands
/// out must be here (a test in editor_widgets checks it against the standard registry).
const std::vector<std::string_view> &widget_order() noexcept;

/// The place of a widget kind in `widget_order()`; kinds outside it come after all known ones.
std::size_t widget_rank(std::string_view kind) noexcept;

/// One category of the palette with its entries in display order.
struct Section
{
    std::string category;
    std::vector<const NodeDoc *> items;
};

/// `hits` (as returned by `search`) split by category in `category_order`. Entries keep the order
/// of `hits`, except that for an empty `query` the `ui` entries follow `widget_rank`, then name.
std::vector<Section> palette_sections(const std::vector<NodeDoc> &types,
                                      const std::vector<const NodeDoc *> &hits, bool empty_query);

/// One line of the box editor's list.
struct Suggestion
{
    std::string insert; // what replaces the word being typed
    std::string label;  // what the list shows
    std::string description;
};

/// What the box editor offers for the text typed so far (06 §6).
struct BoxHint
{
    std::vector<Suggestion> items; // at most `max_suggestions`
    std::string head;              // the text before the word that `insert` replaces
    std::string signature;         // "metro <interval-ms>  @attr …" of the node typed, or ""
    std::string summary;           // its description
};
inline constexpr std::size_t max_suggestions = 8;

/// The `@attributes` a node type declares in its syntax (`[@framing line|slip]`) and mentions in
/// its description (`@min @max …`), in order, without duplicates.
std::vector<std::string> doc_attributes(const NodeDoc &doc);

/// Suggestions for the text of a box: while the first word is typed — names and aliases starting
/// with it, by `(length, name)`; after it — the signature of the node, and for a word starting
/// with `@` the attributes of the node that start with it.
BoxHint box_hint(const std::vector<NodeDoc> &types, std::string_view text);

/// The position of a click to add an object: the middle-ish of the visible area
/// (`0.4 w, 0.35 h` in screen terms, converted by the caller) shifted by `(18 k, 26 k)` with
/// `k = added % 8`.
struct Shift
{
    float dx = 0, dy = 0;
};
Shift add_shift(std::size_t added) noexcept;

} // namespace hy::editor
