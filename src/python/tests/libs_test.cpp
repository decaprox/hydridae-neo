// `.py` node libraries and hot reload (port of library_files_and_hot_reload of
// rust:crates/hy-python/tests/python.rs), libs/lab.py, zero-copy arrays (H-705).
#include <fstream>
#include <thread>

#include <unistd.h>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/python/libs.hpp"
#include "hy/python/node.hpp"

using namespace hy;
using hy::testing::Harness;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

Registry registry()
{
    Registry r = nodes_std::make_registry();
    python::register_nodes(r);
    return r;
}

const char *v1 = R"(
import hydridae

@hydridae.node(description="Scales by a factor", inlets=["x", "k:cold"])
class scale(hydridae.Node):
    def setup(self):
        self.k = self.args[0] if self.args else 2
    def fire(self, x, k=None):
        return x * (k if k is not None else self.k)

@hydridae.node(outlets=["lo", "hi"])
class split(hydridae.Node):
    """Splits a number into floor and fraction."""
    def fire(self, x):
        self.emit(1, x - int(x))
        return int(x)
)";

void write(const fs::path &p, const std::string &text, int bump_s)
{
    std::ofstream(p) << text;
    fs::last_write_time(p, fs::file_time_type::clock::now() + std::chrono::seconds(bump_s));
}

std::string replace(std::string s, const std::string &from, const std::string &to)
{
    s.replace(s.find(from), from.size(), to);
    return s;
}

} // namespace

TEST_CASE("library files and hot reload", "[pylib]")
{
    const fs::path dir = fs::temp_directory_path() / ("hy-pylib-" + std::to_string(::getpid()));
    fs::create_directories(dir / "sub");
    const fs::path file = dir / "mylib.py";
    write(file, v1, 0);
    write(dir / "_private.py", "raise RuntimeError('never loaded')", 0);
    write(dir / "sub" / "deep.py",
          "import hydridae\n@hydridae.node()\nclass one(hydridae.Node):\n    def fire(self, x):\n"
          "        return 1\n",
          0);

    Registry reg = registry();
    auto [libs, problems] = python::Libraries::load(reg, {dir});
    REQUIRE(problems.empty());
    auto types = libs.types();
    std::ranges::sort(types);
    REQUIRE(types == std::vector<std::string>{"deep.one", "mylib.scale", "mylib.split"});
    REQUIRE(reg.get("mylib.split")->doc().description ==
            "Splits a number into floor and fraction.");
    REQUIRE(reg.get("mylib.split")->doc().category == "python");

    Harness h(std::move(reg));
    const NodeId s = h.add("mylib.scale 3");
    REQUIRE(h.engine.ports(s)->inlets.size() == 2);
    REQUIRE(!h.engine.ports(s)->inlets[1].hot);
    const auto out = h.probe(s, 0);
    h.send(s, 0, Value::from(2));
    REQUIRE(out.take() == std::vector{Value::from(6)});
    const NodeId sp = h.add("mylib.split");
    const auto lo = h.probe(sp, 0);
    const auto hi = h.probe(sp, 1);
    h.send(sp, 0, Value::from(2.5));
    REQUIRE(lo.take() == std::vector{Value::from(2)});
    REQUIRE(hi.take() == std::vector{Value::from(0.5)});

    // edit the file: the nodes are recreated with the new code
    REQUIRE(!libs.changed());
    write(file, replace(v1, "return x * (k", "return 1000 + x * (k"), 2);
    REQUIRE(libs.changed());
    auto log = libs.reload_changed(h.engine);
    REQUIRE(log.size() == 1);
    REQUIRE(log[0].find("reloaded") != std::string::npos);
    REQUIRE(log[0].find("(2 types, 2 nodes recreated)") != std::string::npos);
    h.send(s, 0, Value::from(2));
    REQUIRE(out.take() == std::vector{Value::from(1006)});

    // a broken file: an error in the log, the previous types stay
    write(file, "def broken(:\n", 4);
    log = libs.reload_changed(h.engine);
    REQUIRE(log.size() == 1);
    REQUIRE(log[0].starts_with("reload " + file.string() + " failed:\n"));
    REQUIRE(log[0].find("SyntaxError") != std::string::npos);
    REQUIRE(h.engine.registry().get("mylib.scale"));
    h.send(s, 0, Value::from(2));
    REQUIRE(out.take() == std::vector{Value::from(1006)});

    fs::remove(file);
    log = libs.reload_changed(h.engine);
    REQUIRE(log == std::vector<std::string>{"library " + file.string() +
                                            " was removed; its nodes keep running"});
    fs::remove_all(dir);
}

TEST_CASE("libs/lab.py: ema, stats, sine", "[pylib]")
{
    Registry reg = registry();
    auto [libs, problems] = python::Libraries::load(reg, {fs::path(HY_SOURCE_DIR) / "libs"});
    REQUIRE(problems.empty());
    Harness h(std::move(reg));

    const NodeId ema = h.add("lab.ema 0.5");
    const auto e_out = h.probe(ema, 0);
    for (double x : {0.0, 10.0, 10.0})
        h.send(ema, 0, Value::from(x));
    REQUIRE(e_out.take() == std::vector{Value::from(0.0), Value::from(5.0), Value::from(7.5)});

    const NodeId stats = h.add("lab.stats 2");
    const auto mean = h.probe(stats, 0);
    const auto sd = h.probe(stats, 1);
    for (double x : {1.0, 3.0, 5.0})
        h.send(stats, 0, Value::from(x));
    REQUIRE(mean.take() == std::vector{Value::from(1.0), Value::from(2.0), Value::from(4.0)});
    REQUIRE(sd.take() == std::vector{Value::from(0.0), Value::from(1.0), Value::from(1.0)});

    const NodeId sine = h.add("lab.sine 1 @amp 2");
    const auto s_out = h.probe(sine, 0);
    h.advance_ms(250); // a quarter period
    h.bang(sine);
    REQUIRE(std::abs(*s_out.take().front().as_f64() - 2.0) < 1e-9);
}

TEST_CASE("arrays reach numpy without a copy (H-705)", "[pylib]")
{
    Harness h(registry());
    NodeDef def("py");
    def.attrs["code"] = Value::list({Value::string("def fire(x):"),
                                     Value::string("    return x.__array_interface__['data'][0]")});
    const NodeId n = h.engine.add_node(def);
    const auto out = h.probe(n, 0);
    const Value a = Value::array(Array::f64({1.0, 2.0, 3.0}));
    const auto &vec = std::get<std::vector<double>>(a.get_if<Array>()->data());
    h.send(n, 0, a);
    REQUIRE(out.take() == std::vector{Value::from(static_cast<std::int64_t>(
                              reinterpret_cast<std::uintptr_t>(vec.data())))});
}
