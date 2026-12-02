// Stopping the @async worker (T6). A binary of its own: the stop is final for the process, and
// Catch2 runs test cases in random order.
#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/python/node.hpp"
#include "hy/python/watchdog.hpp"

using namespace hy;
using namespace std::chrono_literals;

TEST_CASE("stopping the worker does not hang; later @async calls report an error",
          "[python][async]")
{
    Registry r = nodes_std::make_registry();
    python::register_nodes(r);
    Engine e(std::move(r), ClockMode::Real);
    NodeDef def("py");
    def.attrs["code"] =
        Value::list({Value::string("import time"), Value::string("def fire(x):"),
                     Value::string("    time.sleep(0.2)"), Value::string("    return x")});
    def.attrs["async"] = Value::from(true);
    const NodeId n = e.add_node(def);
    for (int i = 0; i < 5; ++i)
        e.send(PortRef{n, 0}, Value::from(i));
    testing::run_until(e, 50ms, [] { return false; });
    const auto t0 = std::chrono::steady_clock::now();
    python::stop_worker(); // the job in progress finishes, the queued ones are dropped
    REQUIRE(std::chrono::steady_clock::now() - t0 < 1s);
    testing::run_until(e, 50ms, [] { return false; }); // the answer of the job that finished
    e.send(PortRef{n, 0}, Value::from(9));
    testing::run_until(e, 20ms, [] { return false; });
    REQUIRE(*e.node_error(n) == "python worker is gone");
}
