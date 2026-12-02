// The state of a node survives its recreation with the same type (X-29, ADR-0014).
#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"
#include "hy/engine/testing.hpp"

using namespace hy;
using namespace hy::test;
using hy::testing::Harness;

namespace {

/// Counts the values it receives and emits the count; the count is its state. `@shift N` (or the
/// first argument) is added to what it emits; the attribute `skip` is applied in place.
class Count final : public Node
{
public:
    explicit Count(std::int64_t shift)
        : shift_(shift)
    {}
    void on_input(Ctx &ctx, std::size_t, Value) override
    {
        ++count_;
        ctx.emit(0, I(count_ + shift_));
    }
    bool on_attr(Ctx &, std::string_view name, const Value &) override { return name == "skip"; }
    std::optional<Value> save_state() override { return I(count_); }
    void load_state(Ctx &ctx, Value v) override
    {
        loaded_ = true;
        count_ = v.as_i64().value_or(0);
        ctx.post("loaded " + std::to_string(count_));
    }
    void on_start(Ctx &ctx) override
    {
        if (loaded_)
            ctx.post("started after load");
    }

private:
    std::int64_t shift_ = 0;
    std::int64_t count_ = 0;
    bool loaded_ = false;
};

Registry registry()
{
    Registry r;
    for (const char *name : {"count", "other"})
        r.add(NodeDoc(name, "test", "counts"), [](std::span<const Value> args, const Attrs &) {
            const std::int64_t shift = args.empty() ? 0 : args[0].as_i64().value_or(0);
            return std::expected<Instance, std::string>(
                Instance::make<Count>(ports_of(1, 1), shift).with_policy(Policy::Any));
        });
    return r;
}

} // namespace

TEST_CASE("state survives set_args and set_attr", "[state]")
{
    Harness h(registry());
    const NodeId n = h.add("count");
    const auto out = h.probe(n, 0);
    h.send(n, 0, I(0));
    h.send(n, 0, I(0));
    REQUIRE(out.take() == std::vector{I(1), I(2)});

    REQUIRE(h.engine.set_args(n, {I(100)}).has_value());
    h.send(n, 0, I(0));
    REQUIRE(out.take() == std::vector{I(103)}); // count 3, new shift
    const auto logs = h.logs();
    REQUIRE(std::ranges::find(logs, "loaded 2") != logs.end());
    // load_state runs before on_start
    REQUIRE(std::ranges::find(logs, "loaded 2") < std::ranges::find(logs, "started after load"));

    // an attribute on_attr does not apply: recreated, state kept
    REQUIRE(h.engine.set_attr(n, "color", Value::symbol("red")).has_value());
    h.send(n, 0, I(0));
    REQUIRE(out.take() == std::vector{I(104)});
    // one it applies: no recreation, nothing loaded
    h.logs();
    REQUIRE(h.engine.set_attr(n, "skip", I(1)).has_value());
    REQUIRE(h.logs().empty());
}

TEST_CASE("state survives apply_graph and recreate_nodes, not a change of type", "[state]")
{
    Harness h(registry());
    const NodeId n = h.add("count");
    const auto out = h.probe(n, 0);
    h.send(n, 0, I(0));

    Graph target = h.engine.patch().graph;
    target.node_mut(n)->args = {I(10)};
    REQUIRE(h.engine.apply_graph(target).empty());
    h.send(n, 0, I(0));
    REQUIRE(out.take() == std::vector{I(1), I(12)});

    REQUIRE(h.engine.recreate_nodes([](const NodeDef &d) { return d.ty == "count"; }).size() == 1);
    h.send(n, 0, I(0));
    REQUIRE(out.take() == std::vector{I(13)});

    // another type: starts from zero
    target = h.engine.patch().graph;
    target.node_mut(n)->ty = "other";
    target.node_mut(n)->args = {};
    REQUIRE(h.engine.apply_graph(target).empty());
    h.send(n, 0, I(0));
    REQUIRE(out.take() == std::vector{I(1)});
}

TEST_CASE("state is not carried through a stub or a patch load", "[state]")
{
    Harness h(registry());
    const NodeId n = h.add("count");
    h.send(n, 0, I(0));
    Graph target = h.engine.patch().graph;
    target.node_mut(n)->ty = "missing"; // becomes a stub
    h.engine.apply_graph(target);
    target.node_mut(n)->ty = "count";
    h.engine.apply_graph(target);
    const auto out = h.probe(n, 0);
    h.send(n, 0, I(0));
    REQUIRE(out.take() == std::vector{I(1)});
}
