#include <stdexcept>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/engine/node.hpp"

using namespace hy;

namespace {

Value I(std::int64_t i)
{
    return Value::from(i);
}

/// `twice`: doubles its input; the argument is the first value.
class Twice final : public Node
{
public:
    explicit Twice(double initial)
        : initial_(initial)
    {}
    int starts = 0, stops = 0;
    void on_start(Ctx &ctx) override
    {
        ++starts;
        ctx.set_input(1, Value::from(initial_));
    }
    void fire(Ctx &ctx, std::size_t) override
    {
        if (const auto x = ctx.input_f64(0))
            ctx.emit(0, Value::from(*x * 2));
    }
    void on_stop() override { ++stops; }

private:
    double initial_;
};

class Thrower final : public Node
{
public:
    void fire(Ctx &, std::size_t) override { throw std::runtime_error("bad news"); }
};

NodeDoc twice_doc()
{
    return NodeDoc("twice", "math", "Doubles.").alias("x2").with_args("[initial]");
}

std::expected<Instance, std::string> make_twice(std::span<const Value> args, const Attrs &)
{
    if (args.size() > 1)
        return std::unexpected("twice takes at most one argument");
    const double init = args.empty() ? 0.0 : args[0].as_f64().value_or(0.0);
    return Instance::make<Twice>(Ports()
                                     .hot("in", PortType::Number)
                                     .cold("init", PortType::Number)
                                     .outlet("out", PortType::Float),
                                 init);
}

struct State
{
    Inputs inputs;
    std::vector<Emit> out;
    Scheduler sched;
    std::vector<EngineEvent> events;
    std::optional<std::string> error, status;
    std::set<NodeId> ui_dirty;
    Buses buses;
    std::unordered_map<std::string, Value> vars;
    explicit State(std::size_t inlets)
        : inputs(inlets)
    {}
    CtxParts parts(const Instance &i)
    {
        return CtxParts{NodeId{1}, 0,     inputs, i.ports,  i.policy, out, sched,
                        events,    error, status, ui_dirty, buses,    vars};
    }
};

} // namespace

TEST_CASE("registry: register, create and run a test node", "[registry]")
{
    Registry r;
    r.add(twice_doc(), make_twice);
    const auto f = r.get("twice");
    REQUIRE(f != nullptr);
    REQUIRE(f->doc().name == "twice");
    REQUIRE(f->doc().category == "math");

    const std::vector<Value> args{I(5)};
    auto inst = f->create(args, {});
    REQUIRE(inst.has_value());
    REQUIRE(inst->ports.inlets.size() == 2);
    REQUIRE(inst->ports.outlets.size() == 1);
    REQUIRE(inst->policy == Policy::HotCold);
    REQUIRE_FALSE(inst->widget.has_value());
    REQUIRE_FALSE(inst->subpatch.has_value());
    REQUIRE(inst->node != nullptr);

    State st(inst->ports.inlets.size());
    Ctx ctx(st.parts(*inst));
    inst->node->on_start(ctx);
    REQUIRE(ctx.input_f64(1) == 5.0);
    // the default on_input: slot + policy, then fire
    inst->node->on_input(ctx, 0, I(21));
    REQUIRE(st.out.size() == 1);
    REQUIRE(st.out[0].value == Value::from(42.0));
    // a cold inlet does not fire
    inst->node->on_input(ctx, 1, I(1));
    REQUIRE(st.out.size() == 1);
    // the default for the rest does nothing
    inst->node->on_timer(ctx, 1);
    inst->node->on_async(ctx, nullptr);
    inst->node->on_named(ctx, "bus", I(1));
    inst->node->on_ui(ctx, I(1));
    REQUIRE_FALSE(inst->node->on_attr(ctx, "label", Value::symbol("x")));
    REQUIRE_FALSE(inst->node->ui_state().has_value());
    REQUIRE(st.out.size() == 1);
    REQUIRE(st.events.empty());
}

TEST_CASE("registry: a factory reports errors as text", "[registry]")
{
    Registry r;
    r.add(twice_doc(), make_twice);
    const std::vector<Value> args{I(1), I(2)};
    const auto bad = r.get("twice")->create(args, {});
    REQUIRE_FALSE(bad.has_value());
    REQUIRE(bad.error() == "twice takes at most one argument");
}

TEST_CASE("registry: names, aliases, overriding, removal", "[registry]")
{
    Registry r;
    REQUIRE(r.get("twice") == nullptr);
    REQUIRE(r.docs().empty());
    r.add(twice_doc(), make_twice);
    REQUIRE(r.get("x2") == r.get("twice")); // the alias is the same factory
    REQUIRE(r.get("TWICE") == nullptr);

    // a later registration wins, under every name
    r.add(NodeDoc("other", "x", "y").alias("x2"), make_twice);
    REQUIRE(r.get("x2")->doc().name == "other");
    REQUIRE(r.get("twice")->doc().name == "twice");

    // remove by any name removes all of that factory's names
    r.remove("x2");
    REQUIRE(r.get("x2") == nullptr);
    REQUIRE(r.get("other") == nullptr);
    REQUIRE(r.get("twice") != nullptr);
    r.remove("nope"); // unknown: nothing happens
    r.remove("twice");
    REQUIRE(r.names().empty());
}

TEST_CASE("registry: docs lists each type once, sorted; names lists aliases too", "[registry]")
{
    Registry r;
    r.add(NodeDoc("zeta", "c", "d").alias("z"), make_twice);
    r.add(NodeDoc("alpha", "c", "d").alias("a").alias("aa"), make_twice);
    r.add(NodeDoc("+", "math", "d"), make_twice);
    r.add(NodeDoc("array.fft", "array", "d"), make_twice);
    r.add(NodeDoc("lib/abs", "lib", "d"), make_twice);
    r.add(NodeDoc("__probe", "hidden", "d"), make_twice);
    std::vector<std::string> docs;
    for (const NodeDoc *d : r.docs())
        docs.push_back(d->name);
    REQUIRE(docs ==
            std::vector<std::string>{"+", "__probe", "alpha", "array.fft", "lib/abs", "zeta"});
    const auto names = r.names();
    REQUIRE(names.size() == 9);
    REQUIRE(std::ranges::is_sorted(names));
    REQUIRE(r.get("__probe") != nullptr); // hiding is the hub's job, not the registry's
}

TEST_CASE("registry: a copy is independent", "[registry]")
{
    Registry a;
    a.add(twice_doc(), make_twice);
    Registry b = a;
    b.remove("twice");
    REQUIRE(a.get("twice") != nullptr);
    REQUIRE(b.get("twice") == nullptr);
}

TEST_CASE("registry: a custom NodeFactory", "[registry]")
{
    struct F final : NodeFactory
    {
        NodeDoc d{"custom", "t", "d"};
        const NodeDoc &doc() const override { return d; }
        std::expected<Instance, std::string> create(std::span<const Value>,
                                                    const Attrs &attrs) const override
        {
            if (attrs.contains("fail"))
                return std::unexpected("asked to fail");
            return Instance(std::make_unique<Proxy>(), Ports());
        }
    };
    Registry r;
    r.register_factory(std::make_shared<F>());
    REQUIRE(r.get("custom")->create({}, {}).has_value());
    REQUIRE(r.get("custom")->create({}, {{"fail", Value::from(true)}}).error() == "asked to fail");
}

TEST_CASE("instance: builders", "[registry]")
{
    auto g = std::make_shared<Graph>();
    g->add_node(NodeDef("inlet"));
    Instance i = Instance::make<Proxy>(Ports().hot("a", PortType::Any))
                     .with_policy(Policy::AllReady)
                     .with_widget("slider")
                     .with_subpatch(Subpatch{g, 3, true});
    REQUIRE(i.policy == Policy::AllReady);
    REQUIRE(i.widget == "slider");
    REQUIRE(i.subpatch->copies == 3);
    REQUIRE(i.subpatch->select);
    REQUIRE(i.subpatch->graph == g);
    REQUIRE(i.node != nullptr);
    // a proxy does nothing
    State st(1);
    Ctx ctx(st.parts(i));
    i.node->on_input(
        ctx, 0, I(1)); // default on_input stores (policy AllReady, one inlet: fires, no-op fire)
    REQUIRE(st.out.empty());
    REQUIRE(*ctx.input(0) == I(1));
    // Subpatch defaults
    REQUIRE(Subpatch{}.copies == 1);
    REQUIRE_FALSE(Subpatch{}.select);
}

TEST_CASE("node: lifecycle and exceptions at the call boundary", "[registry]")
{
    Instance i = Instance::make<Thrower>(Ports().hot("a", PortType::Any));
    State st(1);
    Ctx ctx(st.parts(i));
    // How the engine calls a callback (M2-03): guarded, the exception ends up in the node's error
    const bool ok = guarded_call(ctx, [&] { i.node->on_input(ctx, 0, I(1)); });
    REQUIRE_FALSE(ok);
    REQUIRE(st.error == "bad news");
    REQUIRE(st.events == std::vector<EngineEvent>{EngineEvent::node_error(NodeId{1}, "bad news")});
    // the node is still usable
    REQUIRE_FALSE(guarded_call(ctx, [&] { i.node->on_input(ctx, 0, I(2)); }));
    REQUIRE(st.events.size() == 1);
    // on_stop is called through the interface and destruction is clean
    auto twice = std::make_unique<Twice>(0);
    Twice *raw = twice.get();
    std::unique_ptr<Node> base = std::move(twice);
    base->on_stop();
    REQUIRE(raw->stops == 1);
}

TEST_CASE("node: not copyable", "[registry]")
{
    STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<Node>);
    STATIC_REQUIRE_FALSE(std::is_copy_assignable_v<Node>);
    STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<Ctx>);
    STATIC_REQUIRE(std::is_move_constructible_v<Instance>);
    STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<Instance>);
}
