// The `py` node end to end through the engine (port of rust:crates/hy-python/tests/python.rs;
// the library tests are in libs_test.cpp).
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/python/node.hpp"

using namespace hy;
using hy::testing::Harness;
using namespace std::chrono_literals;

namespace {

Registry registry()
{
    Registry r = nodes_std::make_registry();
    python::register_nodes(r);
    return r;
}

NodeId py(Harness &h, std::string_view code,
          std::initializer_list<std::pair<const char *, Value>> extra = {},
          std::vector<Value> args = {})
{
    NodeDef def("py", std::move(args));
    std::vector<Value> lines;
    std::string_view rest = code;
    while (true) {
        const auto nl = rest.find('\n');
        lines.push_back(Value::string(rest.substr(0, nl)));
        if (nl == std::string_view::npos)
            break;
        rest.remove_prefix(nl + 1);
    }
    def.attrs["code"] = Value::list(std::move(lines));
    for (const auto &[k, v] : extra)
        def.attrs[k] = v;
    return h.engine.add_node(def);
}

Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}

} // namespace

TEST_CASE("inlets from the signature, hot and cold", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x, y=10):\n    return x * y");
    const Ports &ports = *h.engine.ports(n);
    REQUIRE(ports.inlets.size() == 2);
    REQUIRE((ports.inlets[0].name == "x" && ports.inlets[0].hot));
    REQUIRE((ports.inlets[1].name == "y" && !ports.inlets[1].hot));
    const auto out = h.probe(n, 0);
    h.send(n, 0, I(3));   // y not set yet: the default 10
    h.send(n, 1, F(0.5)); // cold
    h.send(n, 0, I(4));
    REQUIRE(out.take() == std::vector{I(30), F(2.0)});
    REQUIRE(!h.error(n));
}

TEST_CASE("the output comes in the same cascade, depth first", "[py]")
{
    Harness h(registry());
    const NodeId t = h.add("t b b");
    const NodeId p = py(h, "def fire(x):\n    return 'py'");
    h.connect(t, 1, p, 0);
    h.probe_labeled(p, 0, "py");
    h.probe_labeled(t, 0, "left");
    h.bang(t);
    std::vector<std::string> order;
    for (const auto &[label, v] : h.journal())
        order.push_back(label);
    REQUIRE(order == std::vector<std::string>{"py", "left"});
}

TEST_CASE("emit, post, print and state", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h,
                        "def fire(x):\n"
                        "    state['n'] = state.get('n', 0) + 1\n"
                        "    print('got', x)\n"
                        "    emit(1, state['n'])\n"
                        "    post('count', state['n'])\n"
                        "    return x",
                        {{"out", I(2)}});
    const auto o0 = h.probe(n, 0);
    const auto o1 = h.probe(n, 1);
    h.logs();
    h.send(n, 0, Value::symbol("a"));
    h.send(n, 0, Value::symbol("b"));
    REQUIRE(o0.take() == std::vector{Value::symbol("a"), Value::symbol("b")});
    REQUIRE(o1.take() == std::vector{I(1), I(2)});
    REQUIRE(h.logs() == std::vector<std::string>{"got a", "count 1", "got b", "count 2"});
}

TEST_CASE("emit beyond @out is an error", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x):\n    emit(3, x)", {{"out", I(1)}});
    h.send(n, 0, I(1));
    REQUIRE(h.error(n) == "emit to outlet 3, but the node has 1 (set @out)");
    const NodeId none = py(h, "def fire(x):\n    return x", {{"out", I(0)}});
    REQUIRE(h.engine.ports(none)->outlets.empty());
    REQUIRE(h.engine.ports(py(h, "def fire(x):\n    return x", {{"out", I(99)}}))->outlets.size() ==
            32);
}

TEST_CASE("exceptions mark the node and recover", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x):\n    return 1 / x");
    const auto out = h.probe(n, 0);
    h.logs();
    h.send(n, 0, I(0));
    REQUIRE(out.take().empty());
    REQUIRE(h.error(n)->find("ZeroDivisionError") != std::string::npos);
    const auto logs = h.logs();
    REQUIRE(std::ranges::any_of(
        logs, [](const std::string &l) { return l.find("Traceback") != std::string::npos; }));
    h.send(n, 0, I(4));
    REQUIRE(out.take() == std::vector{F(0.25)});
    REQUIRE(!h.error(n)); // success clears the error
}

TEST_CASE("the first argument, a word, is the name; the rest are args", "[py]")
{
    Harness h(registry());
    const char *code = "def fire(x):\n    return [name, *args]";
    const NodeId named = py(h, code, {}, {Value::symbol("noise"), I(5)});
    const auto out = h.probe(named, 0);
    h.send(named, 0, I(0));
    REQUIRE(out.take() == std::vector{Value::list({Value::symbol("noise"), I(5)})});
    // an old patch: a number first is no name, every argument stays in args
    const NodeId old = py(h, code, {}, {I(1), I(2)});
    const auto old_out = h.probe(old, 0);
    h.send(old, 0, I(0));
    REQUIRE(old_out.take() == std::vector{Value::list({Value::symbol(""), I(1), I(2)})});
    // the name is in the traceback
    const NodeId bad = py(h, "def fire(x):\n    return 1 / x", {}, {Value::symbol("div")});
    h.logs();
    h.send(bad, 0, I(0));
    const auto logs = h.logs();
    REQUIRE(std::ranges::any_of(
        logs, [](const std::string &l) { return l.find("<py div>") != std::string::npos; }));
}

TEST_CASE("a syntax error makes a stub, the code stays in the patch", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x)\n    return x");
    REQUIRE(h.error(n)->find("SyntaxError") != std::string::npos);
    REQUIRE(h.engine.patch().graph.node(n)->attrs.contains("code"));
}

TEST_CASE("setup and timers in logical time", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def setup():\n"
                           "    schedule(100, 7)\n"
                           "\n"
                           "def on_timer(token):\n"
                           "    emit(0, [token, now()])\n"
                           "    schedule(100, token + 1)");
    REQUIRE(h.engine.ports(n)->inlets.empty()); // no fire: no inlets
    const auto out = h.probe(n, 0);
    h.advance_ms(250);
    REQUIRE(out.take() == std::vector{Value::list({I(7), F(0.1)}), Value::list({I(8), F(0.2)})});
}

TEST_CASE("scalars, lists, dicts, quantities, waveforms and numpy", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "import numpy as np\n"
                           "def fire(x):\n"
                           "    if isinstance(x, Waveform):\n"
                           "        return Waveform(x.samples * 2, x.dt, x.t0, 'V')\n"
                           "    if isinstance(x, Quantity):\n"
                           "        return Quantity(x.value * 2, x.unit)\n"
                           "    if x is bang:\n"
                           "        return np.arange(3, dtype=float)\n"
                           "    return {'sum': float(np.sum(x)), 'list': [1, 'a', None, True]}");
    const auto out = h.probe(n, 0);
    h.send(n, 0, Value::array(Array::f64({1.0, 2.0, 3.5})));
    h.bang(n);
    h.send(n, 0,
           Value::waveform(Waveform{
               .t0 = Timestamp{5}, .dt = 0.001, .unit = {}, .samples = Array::f64({1.0, -1.0})}));
    h.send(n, 0, Value::quantity(1.5, Symbol::intern("mA")));
    const auto vals = out.take();
    REQUIRE(!h.error(n));
    REQUIRE(vals.size() == 4);
    REQUIRE(
        vals[0] ==
        Value::dict({{Symbol::intern("sum"), F(6.5)},
                     {Symbol::intern("list"),
                      Value::list({I(1), Value::symbol("a"), Value::bang(), Value::from(true)})}}));
    REQUIRE(vals[1] == Value::array(Array::f64({0.0, 1.0, 2.0})));
    REQUIRE(vals[2] == Value::waveform(Waveform{.t0 = Timestamp{5},
                                                .dt = 0.001,
                                                .unit = Symbol::intern("V"),
                                                .samples = Array::f64({2.0, -2.0})}));
    REQUIRE(vals[3] == Value::quantity(3.0, Symbol::intern("mA")));
}

TEST_CASE("arrays reach numpy without a copy, read-only", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x):\n"
                           "    post(x.dtype, x.flags.writeable, x.base is not None)\n"
                           "    return x[::-1]");
    const auto out = h.probe(n, 0);
    h.logs();
    h.send(n, 0, Value::array(Array::f32({1.0f, 2.0f})));
    REQUIRE(h.logs() == std::vector<std::string>{"float32 False True"});
    REQUIRE(out.take() == std::vector{Value::array(Array::f32({2.0f, 1.0f}))});
    h.send(n, 0, Value::array(Array::i64({1, 2, 3})));
    REQUIRE(out.take() == std::vector{Value::array(Array::i64({3, 2, 1}))});
}

TEST_CASE("images as numpy", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(img):\n"
                           "    post(img.shape, img.dtype, int(img[0, 0, 2]))\n"
                           "    return img[::-1, :, :]");
    const auto out = h.probe(n, 0);
    Image img;
    img.width = 1;
    img.height = 2;
    img.stride = 4; // padded rows: the ndarray follows the stride
    img.format = PixelFormat::Bgr8;
    img.data = std::make_shared<const std::vector<std::uint8_t>>(
        std::vector<std::uint8_t>{0, 0, 255, 99, 255, 0, 0, 99});
    h.logs();
    h.send(n, 0, Value::image(img));
    REQUIRE(!h.error(n));
    REQUIRE(h.logs() == std::vector<std::string>{"(2, 1, 3) uint8 255"});
    const ImagePtr r = *out.values().front().get_if<ImagePtr>();
    REQUIRE((r->width == 1 && r->height == 2 && r->format == PixelFormat::Bgr8));
    REQUIRE(*r->data == std::vector<std::uint8_t>{255, 0, 0, 0, 0, 255}); // flipped vertically
}

TEST_CASE("strings come as str and go back as symbols; None is nothing", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x):\n"
                           "    if x == 'none':\n"
                           "        return None\n"
                           "    return [x, type(x).__name__, 2**70, b'ab', (1, 2.5)]");
    const auto out = h.probe(n, 0);
    h.send(n, 0, Value::string("hi"));
    h.send(n, 0, Value::symbol("none"));
    REQUIRE(out.take() ==
            std::vector{
                Value::list({Value::symbol("hi"), Value::symbol("str"), F(1180591620717411303424.0),
                             Value::bytes({'a', 'b'}), Value::list({I(1), F(2.5)})})});
    const NodeId bad = py(h, "def fire(x):\n    return object()");
    h.send(bad, 0, I(1));
    REQUIRE(h.error(bad) == "return value: cannot convert Python object to a value");
}

TEST_CASE("changing the code recreates the node", "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x):\n    return x + 1");
    const auto out = h.probe(n, 0);
    Graph g = h.engine.patch().graph;
    g.node_mut(n)->attrs["code"] =
        Value::list({Value::string("def fire(a, b=0):"), Value::string("    return a * 100")});
    h.engine.apply_graph(g);
    REQUIRE(h.engine.ports(n)->inlets.size() == 2);
    h.send(n, 0, I(2));
    REQUIRE(out.take() == std::vector{I(200)}); // connections to inlet 0 survive
}

TEST_CASE("@async runs on the worker and reports back", "[py]")
{
    Engine e(registry(), ClockMode::Real);
    NodeDef def("py");
    def.attrs["code"] =
        Value::list({Value::string("import time"), Value::string("def fire(x):"),
                     Value::string("    time.sleep(0.02)"), Value::string("    post('done', x)")});
    def.attrs["async"] = Value::from(true);
    const NodeId n = e.add_node(def);
    e.send(PortRef{n, 0}, I(5));
    std::vector<std::string> logs;
    const auto events = testing::wait_for(e, 300ms, [&] { return false; });
    for (const EngineEvent &ev : events)
        if (ev.kind == EngineEvent::Kind::Log)
            logs.push_back(ev.text);
    REQUIRE(logs == std::vector<std::string>{"done 5"});
}

TEST_CASE("editing the code as the inspector does (SetAttr): the error shows, a fix clears it",
          "[py]")
{
    Harness h(registry());
    const NodeId n = py(h, "def fire(x):\n    return x");
    const auto out = h.probe(n, 0);
    REQUIRE(
        h.engine
            .set_attr(n, "code",
                      Value::list({Value::string("def fire(x)"), Value::string("    return x")}))
            .has_value());
    REQUIRE(h.error(n)->find("SyntaxError") != std::string::npos);
    REQUIRE(h.engine
                .set_attr(
                    n, "code",
                    Value::list({Value::string("def fire(x):"), Value::string("    return x * 3")}))
                .has_value());
    REQUIRE(!h.error(n));
    h.send(n, 0, I(2));
    REQUIRE(out.take() == std::vector{I(6)});
}
