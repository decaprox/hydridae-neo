#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

/// Passes everything on: the border between a subpatch and what is around it.
class Through final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value value) override { ctx.emit(0, std::move(value)); }
};

} // namespace

// The engine gives these nodes their meaning (03 §10): the ports of a subpatch or an abstraction
// are the `inlet` and `outlet` nodes inside it.
void register_structure(Registry &r)
{
    const auto through = [](std::span<const Value>,
                            const Attrs &) -> std::expected<Instance, std::string> {
        return Instance::make<Through>(Ports()
                                           .hot("in", PortType::Any, "any value")
                                           .outlet("out", PortType::Any, "the same value"))
            .with_policy(Policy::Any);
    };
    r.add(
        NodeDoc(
            "inlet", "structure",
            "An inlet of the subpatch or abstraction it is in: what arrives there comes out here. "
            "Inlets are numbered left to right. Elsewhere it just passes its input on.")
            .with_args("[name] [@cold]"),
        through);
    r.add(NodeDoc(
              "outlet", "structure",
              "An outlet of the subpatch or abstraction it is in: what arrives here leaves there. "
              "Outlets are numbered left to right.")
              .with_args("[name]"),
          through);
    r.add(NodeDoc("p", "structure",
                  "A subpatch: a patch inside a node. Its inlets and outlets are the `inlet` and "
                  "`outlet` nodes inside. Double-click to open it; select nodes and encapsulate to "
                  "make one.")
              .with_args("[name]"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              // the engine builds subpatches from the node itself; this is the empty one
              return Instance::make<Proxy>(Ports()).with_subpatch(
                  Subpatch{std::make_shared<const Graph>(), 1, false});
          });
    r.add(
        NodeDoc("clone", "structure",
                "N independent copies of an abstraction. The first inlet picks the copy the others "
                "reach (0 = all); every outlet merges the outlets of all copies. Inside, #i is the "
                "copy's number and #n the count.")
            .with_args("<count> <abstraction> [args\xe2\x80\xa6]"),
        [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
            return std::unexpected("clone needs a count and the name of an abstraction");
        });
}

} // namespace hy::nodes_std
