#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"

using namespace hy;
using namespace hy::test;
using Lines = std::vector<std::string>;

namespace {

/// `counter`: emits 1, 2, 3… on every input (state that must survive untouched edits).
/// `@label` is applied in place; any other attribute makes the engine recreate the node.
/// Args: [start]. Ports: 1 inlet, 1 outlet.
class Counter final : public Node
{
public:
    Counter(std::int64_t start, Log *log, std::string name)
        : n_(start)
        , log_(log)
        , name_(std::move(name))
    {
        log_->add(name_ + " created");
    }
    void on_start(Ctx &) override { log_->add(name_ + " start"); }
    void fire(Ctx &ctx, std::size_t) override { ctx.emit(0, Value::from(++n_)); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        log_->add(name_ + " attr " + std::string(name));
        return name == "label";
    }
    void on_stop() override { log_->add(name_ + " stop"); }

private:
    std::int64_t n_;
    Log *log_;
    std::string name_;
};

/// A widget node: `ui_state` is its last value; on_ui stores and echoes it on outlet 0.
class SliderNode final : public Node
{
public:
    void on_ui(Ctx &ctx, Value v) override
    {
        value_ = v;
        ctx.ui_changed();
        ctx.emit(0, v);
    }
    std::optional<Value> ui_state() override { return value_; }

private:
    Value value_ = Value::from(0.0);
};

struct Fixture
{
    Log log;
    Registry registry;
    Fixture()
    {
        registry.add(NodeDoc("counter", "test", "counts").with_args("[start]"),
                     [this](std::span<const Value> args,
                            const Attrs &attrs) -> std::expected<Instance, std::string> {
                         const std::int64_t start = args.empty() ? 0 : args[0].as_i64().value_or(0);
                         std::string name = "c" + std::to_string(++made);
                         (void)attrs;
                         return Instance::make<Counter>(ports_of(1, 1), start, &log, name);
                     });
        registry.add(
            NodeDoc("slider", "ui", "a widget"),
            [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                return Instance::make<SliderNode>(ports_of(0, 1)).with_widget("slider");
            });
        registry.add(
            NodeDoc("sink", "test", "logs"),
            [this](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                auto n = std::make_unique<FnNode>();
                n->input = [this](Ctx &, std::size_t i, const Value &v) {
                    log.add("sink:" + std::to_string(i) + "=" + to_string(v));
                };
                return Instance(std::move(n), ports_of(1, 0));
            });
    }
    int made = 0;
};

Patch make_patch(std::initializer_list<NodeDef> nodes)
{
    Patch p;
    for (NodeDef d : nodes) {
        const NodeId id = d.id;
        if (id.v != 0) {
            REQUIRE(p.graph.insert_node(std::move(d)).has_value());
        } else {
            p.graph.add_node(std::move(d));
        }
    }
    return p;
}

NodeDef def(std::uint32_t id, std::string_view ty, std::vector<Value> args = {})
{
    NodeDef d(ty, std::move(args));
    d.id = NodeId{id};
    return d;
}

} // namespace

// --- load -------------------------------------------------------------------------------------

TEST_CASE("load: nodes are installed, connected and started", "[load]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter", {I(10)}), def(2, "sink")});
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{2})).has_value());
    const LoadReport r = e.load(std::move(p));
    REQUIRE(r.problems.empty());
    REQUIRE(f.log.lines == Lines{"c1 created", "c1 start"});
    e.send(P(NodeId{1}), I(0));
    REQUIRE(f.log.lines.back() == "sink:0=11");
    REQUIRE(e.ports(NodeId{1})->outlets.size() == 1);
    REQUIRE(e.patch().graph.size() == 2);
}

TEST_CASE("load: every on_start runs before any output is delivered", "[load]")
{
    Registry r;
    Log log;
    r.add(NodeDoc("emitter", "t", "d"),
          [&](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              auto n = std::make_unique<FnNode>();
              n->start = [&](Ctx &ctx) {
                  log.add("start emitter");
                  ctx.emit(0, I(1));
              };
              return Instance(std::move(n), ports_of(0, 1));
          });
    r.add(NodeDoc("late", "t", "d"),
          [&](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              auto n = std::make_unique<FnNode>();
              n->start = [&](Ctx &) { log.add("start late"); };
              n->input = [&](Ctx &, std::size_t, const Value &v) {
                  log.add("late<" + to_string(v));
              };
              return Instance(std::move(n), ports_of(1, 0));
          });
    Engine e(r);
    // The emitter has the lower id: without the two-phase start it would emit before `late` started
    Patch p = make_patch({def(1, "emitter"), def(2, "late")});
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{2})).has_value());
    // The routes of a loaded patch exist when on_start emits (`metro @autostart`)
    e.load(std::move(p));
    REQUIRE(log.lines == Lines{"start emitter", "start late", "late<1"});
}

TEST_CASE("load: the previous patch is stopped and forgotten", "[load]")
{
    Fixture f;
    Engine e(f.registry);
    e.load(make_patch({def(1, "counter")}));
    f.log.lines.clear();
    NodeId listener;
    {
        auto n = std::make_unique<FnNode>();
        n->start = [](Ctx &ctx) {
            ctx.listen("bus");
            ctx.set_var("v", I(1));
        };
        listener = e.add_instance(NodeDef("x"), Instance(std::move(n), ports_of(0, 0)));
    }
    (void)listener;
    e.load(make_patch({def(5, "sink")}));
    REQUIRE(f.log.lines == Lines{"c1 stop"});
    REQUIRE(e.ports(NodeId{1}) == nullptr);
    REQUIRE(e.ports(NodeId{5}) != nullptr);
    REQUIRE(e.patch().graph.size() == 1);
    // buses are cleared: a send_bus goes nowhere
    Engine e2(f.registry);
    int named = 0;
    auto n = std::make_unique<FnNode>();
    n->start = [](Ctx &ctx) { ctx.listen("bus"); };
    n->named = [&](Ctx &, std::string_view, const Value &) { ++named; };
    e2.add_instance(NodeDef("l"), Instance(std::move(n), ports_of(0, 0)));
    const NodeId s =
        e2.add_instance(NodeDef("s"), Instance(std::make_unique<FnNode>(), ports_of(1, 0)));
    (void)s;
    e2.load(Patch{});
    REQUIRE(named == 0);
}

TEST_CASE("load: unknown types become stubs that keep args, attrs and connections", "[load][stub]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch(
        {def(1, "counter"), def(2, "from_the_future", {I(1), Value::symbol("x")}), def(3, "sink")});
    p.graph.node_mut(NodeId{2})->attrs["mode"] = Value::symbol("fancy");
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{2}, 1)).has_value());
    REQUIRE(p.graph.connect(P(NodeId{2}, 2), P(NodeId{3})).has_value());
    const std::string before = *p.to_json_string();
    const LoadReport r = e.load(std::move(p));
    REQUIRE(r.problems == Lines{"#2: unknown node type `from_the_future`"});
    REQUIRE(*e.node_error(NodeId{2}) == "unknown node type `from_the_future`");
    // ports are inferred from the connections: inlets 0..1, outlets 0..2; all Any and hot
    const Ports *ports = e.ports(NodeId{2});
    REQUIRE(ports->inlets.size() == 2);
    REQUIRE(ports->outlets.size() == 3);
    REQUIRE(ports->inlets[1].ty == PortType::Any);
    REQUIRE(ports->inlets[1].hot);
    REQUIRE(ports->inlets[0].name == "0");
    REQUIRE(e.policy(NodeId{2}) == Policy::Any);
    // the stub swallows data without complaint
    e.send(P(NodeId{1}), I(0));
    REQUIRE(e.patch().graph.connections().size() == 2);
    // and the document is written back unchanged
    REQUIRE(*e.patch().to_json_string() == before);
}

TEST_CASE("load: connections to ports that do not exist are dropped with a report", "[load][stub]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter"), def(2, "sink")});
    REQUIRE(p.graph.connect(P(NodeId{1}, 0), P(NodeId{2}, 0)).has_value());
    REQUIRE(p.graph.connect(P(NodeId{1}, 5), P(NodeId{2}, 0)).has_value()); // no such outlet
    REQUIRE(p.graph.connect(P(NodeId{1}, 0), P(NodeId{2}, 3)).has_value()); // no such inlet
    const LoadReport r = e.load(std::move(p));
    REQUIRE(r.problems == Lines{"dropped connection #1:5 \xe2\x86\x92 #2:0 (no such port)",
                                "dropped connection #1:0 \xe2\x86\x92 #2:3 (no such port)"});
    REQUIRE(e.patch().graph.connections().size() == 1);
}

TEST_CASE("load: a failing factory is a stub with the box text in the problem", "[load][stub]")
{
    Registry r;
    r.add(NodeDoc("picky", "t", "d"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return std::unexpected("bad args");
          });
    Engine e(r);
    NodeDef d = def(4, "picky", {I(1)});
    d.attrs["a"] = Value::from(true);
    const LoadReport rep = e.load(make_patch({d}));
    REQUIRE(rep.problems == Lines{"#4: cannot create `picky 1 @a`: bad args"});
}

TEST_CASE("load: a loaded .hyp example keeps its bytes", "[load]")
{
    Fixture f;
    Engine e(f.registry);
    const std::string text = R"({
  "format": "hydridae.patch",
  "version": 2,
  "meta": {
    "name": "m",
    "description": "",
    "saved_with": ""
  },
  "nodes": [
    {
      "id": 7,
      "type": "unknown.thing",
      "args": [
        1,
        "a"
      ],
      "attrs": {
        "k": [
          1,
          2.5
        ]
      },
      "pos": [
        1.0,
        2.0
      ]
    }
  ],
  "connections": []
}
)";
    auto p = Patch::from_json_str(text);
    REQUIRE(p.has_value());
    e.load(std::move(*p));
    REQUIRE(*e.patch().to_json_string() == text);
}

// --- live edits -------------------------------------------------------------------------------

TEST_CASE("set_args recreates the node and drops connections that no longer fit", "[edit]")
{
    Registry r;
    Log log;
    // `outs N`: N outlets
    r.add(NodeDoc("outs", "t", "d"),
          [&](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              const auto n = static_cast<std::size_t>(args.empty() ? 1 : *args[0].as_i64());
              return Instance(std::make_unique<FnNode>(), ports_of(1, n));
          });
    r.add(NodeDoc("sink", "t", "d"),
          [&](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance(std::make_unique<FnNode>(), ports_of(1, 0));
          });
    Engine e(r);
    const NodeId a = *e.add_node_text("outs 3");
    const NodeId b = *e.add_node_text("sink");
    REQUIRE(e.connect(P(a, 0), P(b)).has_value());
    REQUIRE(e.connect(P(a, 2), P(b)).has_value());
    const auto dropped = e.set_args(a, {I(1)});
    REQUIRE(dropped.has_value());
    REQUIRE(dropped->size() == 1);
    REQUIRE(dropped->front().from == P(a, 2));
    REQUIRE(e.patch().graph.connections().size() == 1);
    REQUIRE(e.ports(a)->outlets.size() == 1);
    REQUIRE(e.patch().graph.node(a)->args == std::vector<Value>{I(1)});
    REQUIRE(e.set_args(NodeId{99}, {}).error().message == "no node #99");
}

TEST_CASE("set_attr: handled in place keeps the state; refused recreates the node", "[edit]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId c = *e.add_node_text("counter 0");
    e.send(P(c), I(0));
    f.log.lines.clear();
    e.send(P(c), I(0)); // 2nd emit: nothing to see (no connection); state n=2
    // @label is applied in place
    auto r = e.set_attr(c, "label", Value::string("hello"));
    REQUIRE(r.has_value());
    REQUIRE(f.log.lines == Lines{"c1 attr label"});
    REQUIRE(e.patch().graph.node(c)->attrs.at("label") == Value::string("hello"));
    // any other attribute makes the engine recreate the node
    f.log.lines.clear();
    r = e.set_attr(c, "color", Value::symbol("red"));
    REQUIRE(r.has_value());
    REQUIRE(f.log.lines == Lines{"c1 attr color", "c2 created", "c1 stop", "c2 start"});
    REQUIRE(e.set_attr(NodeId{9}, "x", I(1)).error().message == "no node #9");
}

TEST_CASE("set_attr policy: applied directly; a bad value is an error on the node", "[edit]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId c = *e.add_node_text("counter");
    REQUIRE(e.policy(c) == Policy::HotCold);
    REQUIRE(e.set_attr(c, "policy", Value::symbol("all_ready")).has_value());
    REQUIRE(e.policy(c) == Policy::AllReady);
    f.log.lines.clear();
    REQUIRE(e.set_attr(c, "policy", Value::symbol("nope")).has_value());
    REQUIRE(*e.node_error(c) == "invalid @policy `nope`");
    REQUIRE(e.policy(c) == Policy::AllReady); // unchanged
    REQUIRE(f.log.lines.empty());             // the node was not touched
}

TEST_CASE("move_node and set_meta", "[edit]")
{
    Fixture f;
    Engine e(f.registry);
    const NodeId c = *e.add_node_text("counter");
    REQUIRE(e.move_node(c, {5, 6}).has_value());
    REQUIRE(e.patch().graph.node(c)->pos == std::array<float, 2>{5, 6});
    REQUIRE(e.move_node(NodeId{9}, {}).error().message == "no node #9");
    e.set_meta(PatchMeta{"n", "d", "<a>", "v"}, PanelSettings{{800, 600}});
    REQUIRE(e.patch().meta.name == "n");
    REQUIRE(e.patch().meta.args == "<a>");
    REQUIRE(e.patch().panel == PanelSettings{{800, 600}});
    REQUIRE(e.patch().graph.size() == 1); // nodes untouched
}

// --- apply_graph ------------------------------------------------------------------------------

TEST_CASE("apply_graph: untouched nodes keep their state", "[apply]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter"), def(2, "sink")});
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{2})).has_value());
    e.load(p);
    e.send(P(NodeId{1}), I(0));
    e.send(P(NodeId{1}), I(0));
    REQUIRE(f.log.lines.back() == "sink:0=2");
    f.log.lines.clear();
    // the same graph with a node moved and a new node: node 1 must keep counting
    Graph target = p.graph;
    target.node_mut(NodeId{2})->pos = {100, 100};
    NodeDef extra = def(3, "sink");
    REQUIRE(target.insert_node(extra).has_value());
    REQUIRE(e.apply_graph(target).empty());
    e.send(P(NodeId{1}), I(0));
    REQUIRE(f.log.lines.back() == "sink:0=3");
    REQUIRE(std::ranges::count(f.log.lines, "c1 created") == 0);
    REQUIRE(e.patch().graph.node(NodeId{2})->pos == std::array<float, 2>{100, 100});
    REQUIRE(e.ports(NodeId{3}) != nullptr);
}

TEST_CASE("apply_graph: removed nodes stop, new nodes start, changed args recreate", "[apply]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter", {I(0)}), def(2, "counter", {I(100)}), def(3, "sink")});
    e.load(p);
    f.log.lines.clear();
    Graph target;
    REQUIRE(target.insert_node(def(1, "counter", {I(50)})).has_value()); // args changed
    REQUIRE(target.insert_node(def(3, "sink")).has_value());             // same
    REQUIRE(target.insert_node(def(4, "counter")).has_value());          // new
    // node 2 is gone
    REQUIRE(e.apply_graph(target).empty());
    REQUIRE(std::ranges::find(f.log.lines, "c2 stop") != f.log.lines.end()); // node 2 stopped
    REQUIRE(std::ranges::find(f.log.lines, "c1 stop") != f.log.lines.end()); // node 1 recreated
    REQUIRE(std::ranges::count(f.log.lines, "c3 start") == 1);               // node 1, recreated
    REQUIRE(std::ranges::count(f.log.lines, "c4 start") == 1);               // node 4, new
    REQUIRE(e.ports(NodeId{2}) == nullptr);
    REQUIRE(e.ports(NodeId{4}) != nullptr);
    REQUIRE(e.patch().graph.node(NodeId{1})->args == std::vector<Value>{I(50)});
    // ids are kept as in the target, and the next free id continues after the highest
    REQUIRE(e.add_node(NodeDef("sink")).v == 5);
}

TEST_CASE("apply_graph: attribute changes go through on_attr; refusal recreates", "[apply]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter"), def(2, "counter")});
    e.load(p);
    f.log.lines.clear();
    Graph target = p.graph;
    target.node_mut(NodeId{1})->attrs["label"] = Value::symbol("x");   // handled in place
    target.node_mut(NodeId{2})->attrs["color"] = Value::symbol("red"); // refused: recreated
    REQUIRE(e.apply_graph(target).empty());
    REQUIRE(f.log.lines ==
            Lines{"c1 attr label", "c2 attr color", "c3 created", "c2 stop", "c3 start"});
}

TEST_CASE("apply_graph: a removed attribute recreates; `size` never reaches the node", "[apply]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter")});
    p.graph.node_mut(NodeId{1})->attrs["label"] = Value::symbol("x");
    e.load(p);
    f.log.lines.clear();
    Graph target = p.graph;
    target.node_mut(NodeId{1})->attrs["size"] = Value::list({I(1), I(2)});
    REQUIRE(e.apply_graph(target).empty());
    REQUIRE(f.log.lines.empty()); // size only: the node is not even asked
    Graph target2 = target;
    target2.node_mut(NodeId{1})->attrs.erase("label");
    REQUIRE(e.apply_graph(target2).empty());
    REQUIRE(f.log.lines == Lines{"c2 created", "c1 stop", "c2 start"}); // removed -> defaults
    // removing only `size` is not a removal for this purpose
    f.log.lines.clear();
    Graph target3 = target2;
    target3.node_mut(NodeId{1})->attrs.erase("size");
    REQUIRE(e.apply_graph(target3).empty());
    REQUIRE(f.log.lines.empty());
}

TEST_CASE("apply_graph: connections are added, removed and reordered", "[apply]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter"), def(2, "sink"), def(3, "sink")});
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{2})).has_value());
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{3})).has_value());
    e.load(p);
    e.send(P(NodeId{1}), I(0));
    REQUIRE(f.log.lines.back() == "sink:0=1");
    // reorder: 3 before 2
    Graph target = p.graph;
    REQUIRE(target.reorder(P(NodeId{1}), P(NodeId{3}), 0).has_value());
    REQUIRE(e.apply_graph(target).empty());
    f.log.lines.clear();
    e.send(P(NodeId{1}), I(0));
    REQUIRE(f.log.lines.size() == 2);
    // (both sinks log "sink:0=2"; check through the graph order instead)
    REQUIRE(e.patch().graph.outgoing(P(NodeId{1}))[0].to == P(NodeId{3}));
    // remove a connection
    Graph target2 = target;
    REQUIRE(target2.disconnect(P(NodeId{1}), P(NodeId{3})).has_value());
    REQUIRE(e.apply_graph(target2).empty());
    f.log.lines.clear();
    e.send(P(NodeId{1}), I(0));
    REQUIRE(f.log.lines.size() == 1);
    REQUIRE(e.patch().graph.connections().size() == 1);
}

TEST_CASE("apply_graph: stubs get their ports from the new connections; bad ones are dropped",
          "[apply]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter")});
    e.load(p);
    Graph target = p.graph;
    REQUIRE(target.insert_node(def(2, "mystery")).has_value());
    REQUIRE(target.insert_node(def(3, "sink")).has_value());
    REQUIRE(
        target.insert_connection({P(NodeId{1}), P(NodeId{2}, 2), 0}).has_value()); // stub inlet 2
    REQUIRE(target.insert_connection({P(NodeId{1}), P(NodeId{3}, 4), 0})
                .has_value()); // sink has 1 inlet
    const auto problems = e.apply_graph(target);
    REQUIRE(problems == Lines{"#2: unknown node type `mystery`",
                              "dropped connection #1:0 \xe2\x86\x92 #3:4 (no such port)"});
    REQUIRE(e.ports(NodeId{2})->inlets.size() == 3);
    REQUIRE(e.patch().graph.connections().size() == 1);
}

TEST_CASE("apply_graph to an identical graph changes nothing", "[apply]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "counter"), def(2, "sink")});
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{2})).has_value());
    e.load(p);
    f.log.lines.clear();
    (void)e.drain_events();
    REQUIRE(e.apply_graph(p.graph).empty());
    REQUIRE(f.log.lines.empty());
    REQUIRE(e.drain_events().empty());
}

// --- widgets ----------------------------------------------------------------------------------

TEST_CASE("widgets: ui_input is a cascade, ui_state and take_ui_updates", "[ui]")
{
    Fixture f;
    Engine e(f.registry);
    Patch p = make_patch({def(1, "slider"), def(2, "sink"), def(3, "counter")});
    REQUIRE(p.graph.connect(P(NodeId{1}), P(NodeId{2})).has_value());
    e.load(p);
    REQUIRE(*e.widget(NodeId{1}) == "slider");
    REQUIRE(e.widget(NodeId{2}) == nullptr);
    // an installed widget is dirty from the start
    auto upd = e.take_ui_updates();
    REQUIRE(upd.size() == 1);
    REQUIRE(upd[0].first == NodeId{1});
    REQUIRE(upd[0].second == Value::from(0.0));
    REQUIRE(e.take_ui_updates().empty());

    f.log.lines.clear();
    e.ui_input(NodeId{1}, Value::from(0.75));
    REQUIRE(f.log.lines == Lines{"sink:0=0.75"});
    upd = e.take_ui_updates();
    REQUIRE(upd.size() == 1);
    REQUIRE(upd[0].second == Value::from(0.75));
    REQUIRE(*e.ui_state(NodeId{1}) == Value::from(0.75));
    REQUIRE_FALSE(e.ui_state(NodeId{3}).has_value()); // not a widget: ui_state() is empty
    REQUIRE_FALSE(e.ui_state(NodeId{99}).has_value());
    e.ui_input(NodeId{99}, I(1)); // unknown node: nothing happens

    const auto all = e.all_ui_states();
    REQUIRE(all.size() == 1);
    REQUIRE(all[0].first == NodeId{1});
    // a removed widget leaves the dirty set
    e.ui_input(NodeId{1}, Value::from(0.5));
    REQUIRE(e.remove_node(NodeId{1}).has_value());
    REQUIRE(e.take_ui_updates().empty());
}

TEST_CASE("widgets: an exception in ui_state is a node error", "[ui]")
{
    Registry r;
    struct Bad final : Node
    {
        std::optional<Value> ui_state() override { throw std::runtime_error("no state"); }
    };
    r.add(NodeDoc("bad", "ui", "d"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Bad>(ports_of(0, 0)).with_widget("w");
          });
    Engine e(r);
    const NodeId n = *e.add_node_text("bad");
    REQUIRE(e.take_ui_updates().empty());
    REQUIRE(*e.node_error(n) == "no state");
}
