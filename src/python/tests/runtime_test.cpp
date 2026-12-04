// The interpreter and the SDK (M7-01): init from two threads, print goes to the actions, full
// tracebacks, the SDK without NumPy.
#include <thread>

#include "catch_amalgamated.hpp"
#include "hy/python/conv.hpp"
#include "hy/python/runtime.hpp"

using namespace hy;
namespace py = pybind11;

TEST_CASE("init is idempotent and thread-safe", "[python]")
{
    std::expected<void, std::string> a, b;
    std::thread t1([&] { a = python::init(); });
    std::thread t2([&] { b = python::init(); });
    t1.join();
    t2.join();
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(python::init().has_value());
    py::gil_scoped_acquire gil;
    REQUIRE(py::module_::import("sys").attr("modules").contains("hydridae"));
    REQUIRE(py::str(python::sdk().bang.attr("__repr__")()).cast<std::string>() == "bang");
}

TEST_CASE("the SDK is the file of the repository, unchanged", "[python]")
{
    REQUIRE(python::sdk_source().find("def _invoke(obj, name, args, inlet, time):") !=
            std::string_view::npos);
}

TEST_CASE("print inside a call becomes a post action", "[python]")
{
    REQUIRE(python::init().has_value());
    py::gil_scoped_acquire gil;
    const py::tuple made = python::create_inline(
        "def fire(x):\n    print('got', x)\n    return x * 2\n", py::list(), py::dict());
    const py::object obj = made[0];
    const py::tuple r = python::invoke(obj, "fire", py::make_tuple(21), 0, 0.0);
    REQUIRE(r[0].cast<int>() == 42);
    const py::list actions = r[1];
    REQUIRE(actions.size() == 1);
    REQUIRE(py::str(actions[0]).cast<std::string>() == "('post', 'got 21')");
}

TEST_CASE("an exception gives the full traceback and its last line", "[python]")
{
    REQUIRE(python::init().has_value());
    py::gil_scoped_acquire gil;
    const py::tuple made =
        python::create_inline("def fire(x):\n    return 1 / x\n", py::list(), py::dict());
    try {
        python::invoke(made[0], "fire", py::make_tuple(0), 0, 0.0);
        FAIL("no exception");
    } catch (const py::error_already_set &e) {
        const auto [last, full] = python::describe(e);
        REQUIRE(last == "ZeroDivisionError: division by zero");
        REQUIRE(full.starts_with("Traceback (most recent call last):"));
        REQUIRE(full.find("line 2, in fire") != std::string::npos);
    }
}

TEST_CASE("the SDK works without NumPy", "[python]")
{
    REQUIRE(python::init().has_value());
    py::gil_scoped_acquire gil;
    // the SDK itself never imports numpy
    REQUIRE(python::sdk_source().find("import numpy") == std::string_view::npos);
    python::forget_numpy();
    REQUIRE(!python::sdk().numpy);
    const py::tuple made =
        python::create_inline("def fire(x):\n    return [x, x]\n", py::list(), py::dict());
    const py::tuple r = python::invoke(made[0], "fire", py::make_tuple(1), 0, 0.0);
    REQUIRE(py::str(r[0]).cast<std::string>() == "[1, 1]");
}

TEST_CASE("arrays go out as arrays without NumPy: hydridae.Array", "[python]")
{
    REQUIRE(python::init().has_value());
    py::gil_scoped_acquire gil;
    python::forget_numpy();
    // an array comes in as an Array (a list with its kind) and goes out as an array again
    const py::object in = python::to_py(hy::Value::array(hy::Array::i64({1, 2, 3})));
    REQUIRE(py::isinstance(in, python::sdk().array));
    REQUIRE(in.attr("kind").cast<std::string>() == "i64");
    REQUIRE(python::from_py(in).value() == hy::Value::array(hy::Array::i64({1, 2, 3})));
    // made in Python: array(…) of numbers, of a kind
    const py::tuple made = python::create_inline(
        "def fire(x):\n    return array([v * 2 for v in range(x)]), array([1, 0], 'bool')\n",
        py::list(), py::dict());
    const py::tuple r = python::invoke(made[0], "fire", py::make_tuple(3), 0, 0.0);
    const py::tuple both = r[0];
    REQUIRE(python::from_py(both[0]).value() == hy::Value::array(hy::Array::f64({0, 2, 4})));
    REQUIRE(python::from_py(both[1]).value() == hy::Value::array(hy::Array::boolean({1, 0})));
    // a list is a list, an Array of something else is refused
    REQUIRE(python::from_py(py::list(py::make_tuple(1, 2))).value()->get_if<hy::ListPtr>());
    REQUIRE(!python::from_py(python::sdk().array(py::make_tuple("a"))).has_value());
}
