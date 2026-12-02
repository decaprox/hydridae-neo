// The watchdog (07 §1.5) and @async (07 §1.3): an endless loop is interrupted and the node lives
// on; @async does not block cascades and answers in order; stopping the worker does not hang.
#include <thread>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/python/node.hpp"
#include "hy/python/watchdog.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

Registry registry()
{
    Registry r = nodes_std::make_registry();
    python::register_nodes(r);
    return r;
}

NodeDef py_def(std::initializer_list<const char *> lines, bool async = false)
{
    NodeDef def("py");
    std::vector<Value> code;
    for (const char *l : lines)
        code.push_back(Value::string(l));
    def.attrs["code"] = Value::list(std::move(code));
    if (async)
        def.attrs["async"] = Value::from(true);
    return def;
}

} // namespace

TEST_CASE("an endless loop is interrupted; the node lives on", "[python][watchdog]")
{
    python::set_call_timeout(200ms);
    testing::Harness h(registry());
    const NodeId n = h.engine.add_node(
        py_def({"def fire(x):", "    if x == 'spin':", "        while True:", "            pass",
                "    return x"}));
    const auto out = h.probe(n, 0);
    const auto t0 = std::chrono::steady_clock::now();
    h.send(n, 0, Value::symbol("spin"));
    REQUIRE(std::chrono::steady_clock::now() - t0 < 2s);
    REQUIRE(h.error(n) == "python call exceeded 200 ms");
    REQUIRE(out.take().empty());
    // the node is still there and works; no stray Timeout hits the next call
    h.send(n, 0, Value::from(5));
    REQUIRE(out.take() == std::vector{Value::from(5)});
    REQUIRE(!h.error(n));
    // a fast call is not touched
    for (int i = 0; i < 20; ++i)
        h.send(n, 0, Value::from(i));
    REQUIRE(out.take().size() == 20);
    python::set_call_timeout(0ms);
}

TEST_CASE("Timeout is a BaseException: `except Exception` does not swallow it",
          "[python][watchdog]")
{
    python::set_call_timeout(150ms);
    testing::Harness h(registry());
    const NodeId n = h.engine.add_node(
        py_def({"def fire(x):", "    try:", "        while True:", "            pass",
                "    except Exception:", "        return 'swallowed'"}));
    const auto out = h.probe(n, 0);
    h.send(n, 0, Value::bang());
    REQUIRE(h.error(n) == "python call exceeded 150 ms");
    REQUIRE(out.take().empty());
    python::set_call_timeout(0ms);
}

TEST_CASE("@async does not block cascades and answers in the order sent", "[python][async]")
{
    Engine e(registry(), ClockMode::Real);
    const NodeId slow = e.add_node(
        py_def({"import time", "def fire(x):", "    time.sleep(0.05)", "    return x"}, true));
    const auto answers = testing::probe(e, slow, 0);
    const NodeId fast = *e.add_node_text("+ 1");
    const auto sums = testing::probe(e, fast, 0);
    for (int i = 1; i <= 3; ++i)
        e.send(PortRef{slow, 0}, Value::from(i));
    e.send(PortRef{fast, 0}, Value::from(10));
    // the sum arrives while Python still sleeps on the first job: the engine did not wait
    testing::wait_for(e, 1000ms, [&] { return sums.len() >= 1; });
    REQUIRE(sums.values() == std::vector{Value::from(11.0)});
    REQUIRE(answers.len() == 0);
    testing::wait_for(e, 3000ms, [&] { return answers.len() >= 3; });
    REQUIRE(answers.values() == std::vector{Value::from(1), Value::from(2), Value::from(3)});
}

TEST_CASE("free-threaded CPython", "[python]")
{
#ifndef Py_GIL_DISABLED
    HY_SKIP("this build links the CPython with a GIL (python3.14t is not used)");
#else
    SUCCEED("free-threaded: the tests above ran without a GIL");
#endif
}
