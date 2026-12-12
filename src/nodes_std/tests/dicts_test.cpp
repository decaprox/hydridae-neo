// Dictionaries (`dict`, `dict.*`), `csv.read` (owner, 2026-12-08) and `csv.write` (2026-12-12).
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::nodes_std;
using hy::testing::Harness;

namespace {

Harness h()
{
    return Harness(make_registry());
}
Value I(std::int64_t i)
{
    return Value::from(i);
}
Value S(const char *s)
{
    return Value::symbol(s);
}
const std::map<Symbol, Value> &entries(const Value &v)
{
    const auto *d = v.get_if<DictPtr>();
    REQUIRE(d != nullptr);
    return **d;
}
const std::vector<Value> &items(const Value &v)
{
    const auto *l = v.get_if<ListPtr>();
    REQUIRE(l != nullptr);
    return **l;
}
std::vector<double> array_of(const Value &v)
{
    const auto *a = v.get_if<Array>();
    REQUIRE(a != nullptr);
    std::vector<double> out;
    for (std::size_t i = 0; i < a->size(); ++i)
        out.push_back(a->get_f64(i).value_or(-1));
    return out;
}
Value at(const Value &dict, const char *key)
{
    return entries(dict).at(Symbol::intern(key));
}

/// A file in a fresh temporary folder, removed with it.
struct TempFile
{
    std::filesystem::path dir, path;
    explicit TempFile(std::string_view text)
    {
        dir = std::filesystem::temp_directory_path() /
              ("hy-csv-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        std::filesystem::create_directories(dir);
        path = dir / "t.csv";
        std::ofstream(path, std::ios::binary) << text;
    }
    ~TempFile() { std::filesystem::remove_all(dir); }
};

std::string slurp(const std::filesystem::path &p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

TEST_CASE("dict objects", "[dict]")
{
    Harness hh = h();
    const auto run = [&](const char *box, const Value &in, int inlet = 0, Value right = {}) {
        const NodeId n = hh.add(box);
        const bool get = std::string_view(box).starts_with("dict.get");
        auto o = hh.probe(n, 0);
        std::optional<testing::Probe> miss;
        if (get)
            miss = hh.probe(n, 1);
        if (inlet > 0)
            hh.send(n, inlet, std::move(right));
        hh.send(n, 0, in);
        auto got = o.take();
        if (got.empty() && miss) {
            auto m = miss->take();
            REQUIRE(m.size() == 1);
            return Value::list({S("missing"), m[0]});
        }
        REQUIRE(got.size() == 1);
        return got[0];
    };
    const Value d = run("dict.from", Value::list({S("a"), I(1), S("b"), I(2)}));
    REQUIRE(entries(d).size() == 2);
    REQUIRE(at(d, "b") == I(2));
    // pairs, and values on the left for keys on the right
    REQUIRE(run("dict.from", Value::list({Value::list({S("x"), I(5)})})) ==
            Value::dict({{Symbol::intern("x"), I(5)}}));
    REQUIRE(at(run("dict.from", Value::list({I(7), I(8)}), 1, Value::list({S("p"), S("q")})),
               "q") == I(8));

    REQUIRE(run("dict.get b", d) == I(2));
    REQUIRE(run("dict.get z", d) == Value::list({S("missing"), S("z")}));
    REQUIRE(at(run("dict.set c 3", d), "c") == I(3));
    REQUIRE(entries(run("dict.remove a", d)).size() == 1);
    REQUIRE(run("dict.has a", d) == Value::from(true));
    REQUIRE(run("dict.has z", d) == Value::from(false));
    REQUIRE(items(run("dict.keys", d)) == std::vector<Value>{S("a"), S("b")});
    REQUIRE(items(run("dict.values", d)) == std::vector<Value>{I(1), I(2)});
    REQUIRE(run("dict.len", d) == I(2));
    REQUIRE(at(run("dict.merge", d, 1, Value::dict({{Symbol::intern("a"), I(9)}})), "a") == I(9));
    REQUIRE(items(run("dict.pairs", d)).at(1) == Value::list({S("b"), I(2)}));
    // nested: a list of keys goes down
    const Value nested = Value::dict({{Symbol::intern("outer"), d}});
    REQUIRE(run("dict.get", nested, 1, Value::list({S("outer"), S("a")})) == I(1));
    // a number as a key is its text
    REQUIRE(at(run("dict.set 5 x", d), "5") == S("x"));
    // not a dict: an error, nothing out
    const NodeId bad = hh.add("dict.len");
    auto o = hh.probe(bad, 0);
    hh.send(bad, 0, I(3));
    REQUIRE(o.take().empty());
    REQUIRE(hh.error(bad).has_value());
}

TEST_CASE("dict keeps one and is changed by messages", "[dict]")
{
    Harness hh = h();
    const NodeId n = hh.add("dict a 1");
    auto out = hh.probe(n, 0), val = hh.probe(n, 1), miss = hh.probe(n, 2);
    hh.bang(n);
    REQUIRE(out.take() == std::vector<Value>{Value::dict({{Symbol::intern("a"), I(1)}})});
    hh.send(n, 0, Value::list({S("set"), S("b"), I(2), I(3)}));
    REQUIRE(at(out.take().at(0), "b") == Value::list({I(2), I(3)}));
    hh.send(n, 0, Value::list({S("get"), S("a")}));
    REQUIRE(val.take() == std::vector<Value>{I(1)});
    hh.send(n, 0, Value::list({S("get"), S("nope")}));
    REQUIRE(miss.take() == std::vector<Value>{S("nope")});
    hh.send(n, 0, Value::list({S("remove"), S("a")}));
    REQUIRE(entries(out.take().at(0)).size() == 1);
    hh.send(n, 1, Value::dict({{Symbol::intern("z"), I(0)}})); // quietly
    REQUIRE(out.take().empty());
    hh.send(n, 0, S("clear"));
    REQUIRE(entries(out.take().at(0)).empty());
}

TEST_CASE("csv.read reads a file into rows, arrays, a dict or records", "[csv]")
{
    // `;` and a decimal comma, as Excel writes them in a Russian locale; a BOM; CRLF
    const TempFile f("\xEF\xBB\xBFtime;pressure;note\r\n0;966,1;a\r\n0,5;966,3;\"b;c\"\r\n");
    Harness hh = h();
    const auto load = [&](const std::string &attrs) { // the path first: an attribute takes the rest
        const NodeId n = hh.add("csv.read " + f.path.string() + " " + attrs);
        auto o = hh.probe(n, 0);
        hh.bang(n);
        auto got = o.take();
        INFO(hh.error(n).value_or(""));
        REQUIRE(got.size() == 1);
        return got[0];
    };
    const Value rows = load("");
    REQUIRE(items(rows).size() == 2); // the header is guessed and left out
    REQUIRE(items(items(rows)[1]) ==
            std::vector<Value>{Value::from(0.5), Value::from(966.3), Value::string("b;c")});
    REQUIRE(items(items(rows)[0])[0] == I(0));

    const Value d = load("@as dict");
    REQUIRE(array_of(at(d, "pressure")) == std::vector<double>{966.1, 966.3});
    REQUIRE(items(at(d, "note")) == std::vector<Value>{Value::string("a"), Value::string("b;c")});

    const Value arrays = load("@as array");
    REQUIRE(array_of(items(arrays)[0]) == std::vector<double>{0, 0.5});

    const Value recs = load("@as records");
    REQUIRE(at(items(recs)[1], "note") == Value::string("b;c"));

    // header off: every row is data, columns by number
    const Value raw = load("@header 0 @as dict");
    REQUIRE(items(at(raw, "0")).size() == 3);
}

TEST_CASE("csv.read: one column is one array; open another file; errors", "[csv]")
{
    const TempFile one("1\n2\n\n3\n");
    Harness hh = h();
    const NodeId n = hh.add("csv.read @as array");
    auto o = hh.probe(n, 0);
    hh.bang(n);
    REQUIRE(o.take().empty());
    REQUIRE(hh.error(n).has_value()); // no file yet
    hh.send(n, 0, Value::list({S("open"), Value::string(one.path.string())}));
    REQUIRE(array_of(o.take().at(0)) == std::vector<double>{1, 2, 3});
    hh.send(n, 0, Value::list({S("as"), S("rows")})); // again in another form, not read again
    REQUIRE(items(o.take().at(0)).size() == 3);
    hh.send(n, 0, Value::list({S("open"), Value::string("/nonexistent/x.csv")}));
    REQUIRE(o.take().empty());
    REQUIRE(hh.error(n).value_or("").contains("cannot open"));
}

TEST_CASE("csv.write appends rows, records and tables, and keeps what is there", "[csv]")
{
    const TempFile f("");
    const std::filesystem::path out = f.dir / "sub" / "log.csv"; // the folder is made
    Harness hh = h();
    const NodeId w = hh.add("csv.write " + out.string() + " @header time,value,note");
    hh.send(w, 0, Value::list({Value::from(0.5), I(3), Value::string("a,b")}));
    INFO(hh.error(w).value_or(""));
    REQUIRE_FALSE(hh.error(w).has_value());
    REQUIRE(slurp(out) == "time,value,note\n0.5,3,\"a,b\"\n"); // on the disk at once
    // a record in the header's columns; a missing one is empty, an unknown one left out
    hh.send(w, 0,
            Value::dict({{Symbol::intern("value"), Value::from(1.25)},
                         {Symbol::intern("time"), I(1)},
                         {Symbol::intern("other"), I(9)}}));
    REQUIRE(slurp(out) == "time,value,note\n0.5,3,\"a,b\"\n1,1.25,\n");
    hh.bang(w); // nothing more to write
    REQUIRE(std::string(*hh.engine.node_status(w)).contains("2 rows"));

    // a node made again (an edit of the box) appends: nothing written is lost
    const NodeId w2 = hh.add("csv.write " + out.string() + " @header time,value,note");
    hh.send(w2, 0, Value::list({I(2), I(4), Value::string("say \"hi\"")}));
    REQUIRE(slurp(out) == "time,value,note\n0.5,3,\"a,b\"\n1,1.25,\n2,4,\"say \"\"hi\"\"\"\n");
    // clear empties it; the header comes again
    hh.send(w2, 0, S("clear"));
    hh.send(w2, 0, Value::list({I(7)}));
    REQUIRE(slurp(out) == "time,value,note\n7\n");
}

TEST_CASE("csv.write takes what csv.read gives, and csv.read reads it back", "[csv]")
{
    const TempFile src("t;p\n0;1,5\n1;2,5\n");
    const std::filesystem::path out = src.dir / "copy.csv";
    Harness hh = h();
    const auto read = [&](const std::string &box) {
        const NodeId n = hh.add(box);
        auto o = hh.probe(n, 0);
        hh.bang(n);
        return o.take().at(0);
    };
    const NodeId w = hh.add("csv.write @sep ;");
    hh.send(w, 0, Value::list({S("open"), Value::string(out.string())}));
    // a dict of columns: as many rows as the longest, the keys as the header
    hh.send(w, 0, read("csv.read " + src.path.string() + " @as dict"));
    REQUIRE(slurp(out) == "p;t\n1.5;0\n2.5;1\n");
    // records, and rows
    hh.send(w, 0, S("clear"));
    hh.send(w, 0, read("csv.read " + src.path.string() + " @as records"));
    REQUIRE(slurp(out) == "p;t\n1.5;0\n2.5;1\n");
    hh.send(w, 0, S("clear"));
    hh.send(w, 0, read("csv.read " + src.path.string() + " @as rows"));
    REQUIRE(slurp(out) == "0;1.5\n1;2.5\n");
    // ... and it reads back as it was
    const Value back = read("csv.read " + out.string() + " @header 0");
    REQUIRE(items(items(back)[1]) == std::vector<Value>{I(1), Value::from(2.5)});
    // a list with an array in it: its values are cells
    hh.send(w, 0, S("clear"));
    hh.send(w, 0, Value::list({S("x"), Value::array(Array::f64({1, 2.5}))}));
    REQUIRE(slurp(out) == "x;1;2.5\n");
}

TEST_CASE("csv.write: no file, a bad separator, a file it cannot write", "[csv]")
{
    Harness hh = h();
    const NodeId w = hh.add("csv.write");
    hh.send(w, 0, Value::list({I(1)}));
    REQUIRE(hh.error(w).value_or("").contains("no file"));
    hh.send(w, 0, Value::list({S("open"), Value::string("/proc/hy-nope/x.csv")}));
    hh.send(w, 0, Value::list({I(1)}));
    REQUIRE(hh.error(w).value_or("").contains("cannot write"));
    REQUIRE(hh.error(hh.add("csv.write x.csv @sep ab")).value_or("").contains("@sep"));
}
