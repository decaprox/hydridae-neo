// Reference generation (03-engine §14; rust:crates/hy-engine/src/docs.rs): a Markdown page for
// all node types and a help patch for each node. Everything comes from the Registry: the
// description, the argument syntax and the ports of a real instance. The output reproduces
// docs/nodes.md and examples/help/*.hyp byte for byte.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "hy/core/patch.hpp"
#include "hy/engine/node.hpp"

namespace hy::docs {

/// What the documentation knows about one node type.
struct NodeInfo
{
    NodeDoc doc;
    /// Ports of an instance, if one could be created.
    std::optional<Ports> ports;
    /// Arguments the instance was created with (sample arguments if it needs some).
    std::vector<Value> sample_args;
};

/// One sample argument (`Int(1)`) per required `<…>` placeholder of an argument syntax; a
/// placeholder inside an optional `[…]` group is skipped.
std::vector<Value> sample_args(std::string_view syntax);

/// Creates a sample instance of `doc` to read its ports from: without arguments, then with sample
/// ones.
NodeInfo describe(const Registry &registry, const NodeDoc &doc);

/// All node types with their ports, sorted by (category, name).
std::vector<NodeInfo> collect(const Registry &registry);

/// The reference of all node types as Markdown.
std::string markdown(const Registry &registry);

/// A name that is safe as a file name, different for every node name: `array.fft` stays, `<=`
/// becomes `op_lt_eq`, `lib/abs` becomes `lib__abs`.
std::string file_name(std::string_view node);

/// A small patch that shows a node at work: a source for the first inlet and a `print` on every
/// outlet. nullopt if the node cannot be created.
std::optional<Patch> help_patch(const Registry &registry, const NodeDoc &doc);

} // namespace hy::docs
