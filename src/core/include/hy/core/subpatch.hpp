// Subpatches and abstractions: the interface of a graph, argument substitution, encapsulation
// (02-core §9, ADR-0009). Pure functions over Graph.
//
// A graph used as a subpatch (`p`) or an abstraction gets its inlets and outlets from the `inlet`
// and `outlet` nodes inside it, left to right (ties by node id). Arguments of the instance are
// visible inside as `#1`, `#2`…; `#0` is unique to the instance, `#i` and `#n` are the index and
// the number of copies under `clone`.
#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/graph.hpp"
#include "hy/core/ports.hpp"

namespace hy::subpatch {

inline constexpr std::string_view inlet_type = "inlet";
inline constexpr std::string_view outlet_type = "outlet";
inline constexpr std::string_view subpatch_type = "p";

/// The `inlet` and `outlet` nodes of a graph, in port order: by (pos.x in IEEE total order, id).
struct Interface
{
    std::vector<NodeId> inlets;
    std::vector<NodeId> outlets;
    friend bool operator==(const Interface &, const Interface &) = default;
};

Interface interface(const Graph &g);

/// Ports of a node whose subpatch is `g`: an inlet is hot unless `@cold` is truthy; the name is the
/// first argument (Symbol or String) or `in{k}` / `out{k}`; every type is Any.
Ports ports(const Graph &g);

/// What `#…` stands for inside an instance of an abstraction.
struct Subst
{
    std::span<const Value> args; // `#1`, `#2`…
    std::int64_t instance = 0;   // `#0`
    std::int64_t index = 1;      // `#i`, 1-based under `clone`
    std::int64_t count = 1;      // `#n`
    /// Argument numbers that were used but not given (they are replaced by Int(0)).
    std::set<std::size_t> missing;

    Subst(std::span<const Value> args_, std::int64_t instance_)
        : args(args_)
        , instance(instance_)
    {}

    /// `v` with every `#…` replaced. Symbol and String by text (a String stays a String), List
    /// recursively, everything else unchanged. A text that is exactly one token becomes the value
    /// itself (`#1` -> Int(5)); otherwise the pieces are glued into a Symbol.
    Value apply(const Value &v);

    /// Applies to every attribute except hidden_attrs (code is another language: `# comment` is not
    /// an argument).
    Attrs apply_attrs(const Attrs &attrs);

private:
    std::optional<Value> text(std::string_view s);
};

/// Moves `ids` of `g` into a new embedded subpatch node and returns its id. Connections that cross
/// the border go through new `inlet`/`outlet` nodes: one per distinct inner target port and per
/// distinct inner source port, placed left to right like the nodes they serve. Error text:
/// `nothing selected` when none of `ids` exists.
std::expected<NodeId, std::string> encapsulate(Graph &g, std::span<const NodeId> ids);

} // namespace hy::subpatch
