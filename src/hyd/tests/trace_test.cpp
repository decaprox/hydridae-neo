// A port of the unit tests of rust:crates/hyd/src/trace.rs, plus the end-to-end checks of the
// binary-independent parts of `hyd run`.
#include "catch_amalgamated.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "trace.hpp"

using namespace hy;
using namespace hy::hyd;
using Lines = std::vector<std::string>;

namespace {

const char *metro_patch = R"({"format":"hydridae.patch","version":2,"nodes":[
    {"id":1,"type":"metro","args":[100],"attrs":{"autostart":true},"pos":[0,0]},
    {"id":2,"type":"print","args":["p"],"pos":[0,40]}],
    "connections":[{"from":[1,0],"to":[2,0],"order":0}]})";

const char *plus_patch = R"({"format":"hydridae.patch","version":2,"nodes":[
    {"id":1,"type":"+","args":[1],"pos":[0,0]}],"connections":[]})";

std::string run_text(const char *patch, std::string_view script, double until_ms,
                     std::vector<std::string_view> probes = {})
{
    Registry registry = nodes_std::make_registry();
    register_probe(registry);
    auto steps = parse_script(script, "script");
    REQUIRE(steps.has_value());
    TraceOptions opts;
    opts.until_ms = until_ms;
    for (const auto p : probes) {
        auto spec = ProbeSpec::parse(p);
        REQUIRE(spec.has_value());
        opts.probes.push_back(*spec);
    }
    auto text = trace(std::move(registry), *Patch::from_json_str(patch), *steps, opts);
    REQUIRE(text.has_value());
    return *text;
}

Lines split(const std::string &s)
{
    Lines out;
    std::size_t pos = 0;
    while (pos < s.size()) {
        const auto nl = s.find('\n', pos);
        out.push_back(s.substr(pos, nl - pos));
        pos = nl == std::string::npos ? s.size() : nl + 1;
    }
    return out;
}

} // namespace

TEST_CASE("a_metro_ticks_at_logical_times", "[trace]")
{
    const Lines lines = split(run_text(metro_patch, "", 350.0));
    REQUIRE(lines.size() == 5);
    REQUIRE(lines[0] == "0.000\tlog\t#2\tp: bang");
    REQUIRE(lines[1] == "100.000\tlog\t#2\tp: bang");
    REQUIRE(lines[2] == "200.000\tlog\t#2\tp: bang");
    REQUIRE(lines[3] == "300.000\tlog\t#2\tp: bang");
    REQUIRE(lines[4].starts_with("# metrics cascades="));
}

TEST_CASE("the_trace_is_reproducible", "[trace]")
{
    const char *script = "10 send 1 0 5\n20 send 1 0 2.5\n";
    REQUIRE(run_text(plus_patch, script, 100.0, {"1:0"}) ==
            run_text(plus_patch, script, 100.0, {"1:0"}));
}

TEST_CASE("script_values_reach_the_probe_in_time_order", "[trace]")
{
    // lines are given out of order: time wins, equal times keep the file order
    const Lines lines =
        split(run_text(plus_patch, "20 send 1 0 2.5\n10 send 1 0 5  # comment\n20 send 1 0 1 2\n",
                       100.0, {"1:0"}));
    REQUIRE(lines[0] == "10.000\tprobe\t1:0\t6.0");
    REQUIRE(lines[1] == "20.000\tprobe\t1:0\t3.5");
    // a list `1 2` on the left inlet sets both operands: 1 + 2
    REQUIRE(lines[2] == "20.000\tprobe\t1:0\t3.0");
}

TEST_CASE("probes_see_what_nodes_send_while_loading", "[trace]")
{
    const char *patch = R"({"format":"hydridae.patch","version":2,"nodes":[
        {"id":1,"type":"loadbang","pos":[0,0]}],"connections":[]})";
    REQUIRE(run_text(patch, "", 10.0, {"1:0"}).starts_with("0.000\tprobe\t1:0\tbang\n"));
}

TEST_CASE("errors_problems_and_status_are_reported", "[trace]")
{
    const Lines lines = split(run_text(
        plus_patch, "5 send 1 0 foo\n6 send 9 0 1\n7 send 1 4 1\n8 send 1 0 2\n", 20.0, {"3:0"}));
    REQUIRE(lines[0] == "0.000\tproblem\t-\tprobe 3:0: no node #3");
    REQUIRE(lines[1] == "5.000\terror\t#1\tleft operand must be a number, got `foo`");
    REQUIRE(lines[2] == "6.000\tproblem\t-\tsend: no node #9");
    REQUIRE(lines[3] == "7.000\tproblem\t-\tsend: node #1 has no inlet 4");
    REQUIRE(lines[4] == "8.000\tok\t#1\t");
}

TEST_CASE("script_values_follow_the_box_syntax", "[trace]")
{
    REQUIRE(*parse_script_value("") == Value::bang());
    REQUIRE(*parse_script_value("bang") == Value::bang());
    REQUIRE(*parse_script_value("0.5") == Value::from(0.5));
    REQUIRE(*parse_script_value("7") == Value::from(7));
    REQUIRE(*parse_script_value("\"a b\"") == Value::string("a b"));
    REQUIRE(*parse_script_value("set 1 2") ==
            Value::list({Value::symbol("set"), Value::from(1), Value::from(2)}));
    REQUIRE_FALSE(parse_script_value("1 @x").has_value());
}

TEST_CASE("script_errors_name_the_line", "[trace]")
{
    auto e = parse_script("0 send 1 0 1\nx send 1 0 1\n", "s.txt");
    REQUIRE_FALSE(e.has_value());
    REQUIRE(e.error().starts_with("s.txt:2: "));
    e = parse_script("0 frob 1\n", "s");
    REQUIRE(e.error().find("unknown command `frob`") != std::string::npos);
    e = parse_script("0 send 1\n", "s");
    REQUIRE(e.error().find("an inlet expected") != std::string::npos);
    REQUIRE_FALSE(parse_script("0 load\n", "s").has_value());
    // a `#` inside a string is not a comment
    const auto s = parse_script("0 send 1 0 \"a#b\"\n", "s");
    REQUIRE(s.has_value());
    REQUIRE(s->size() == 1);
    REQUIRE((*s)[0].action.kind == Action::Kind::Send);
    REQUIRE((*s)[0].action.node == NodeId{1});
    REQUIRE((*s)[0].action.inlet == 0);
    REQUIRE((*s)[0].action.value == Value::string("a#b"));
}

TEST_CASE("script: every command, node ids with and without #, bad numbers", "[trace]")
{
    const auto s =
        parse_script("1 send 3 2 7\n2 ui 4 true\n3 attr 5 min 0\n4 load other.hyp\n", "s");
    REQUIRE(s.has_value());
    REQUIRE(s->size() == 4);
    REQUIRE((*s)[0].action.node == NodeId{3});
    REQUIRE((*s)[0].action.inlet == 2);
    REQUIRE((*s)[1].action.kind == Action::Kind::Ui);
    REQUIRE((*s)[1].action.value == Value::from(true));
    REQUIRE((*s)[2].action.name == "min");
    REQUIRE((*s)[3].action.path == std::filesystem::path("other.hyp"));
    REQUIRE((*s)[3].at == Time::from_millis(4));
    for (const char *bad : {"-1 send 1 0 1", "x send 1 0 1", "1 send q 0 1", "1 send 1 z 1",
                            "1 send 1 70000 1", "1", "1 ui", "1 attr 1"})
        REQUIRE_FALSE(parse_script(bad, "s").has_value());
    // `#` starts a comment even in a node id (as in the Rust tool): `send #3` has no node
    REQUIRE_FALSE(parse_script("1 send #3 2 7", "s").has_value());
    // blank lines and comments are skipped; equal times keep the file order
    const auto t = parse_script("\n# c\n5 send 1 0 1\n5 send 1 0 2\n", "s");
    REQUIRE(t->size() == 2);
    REQUIRE((*t)[0].action.value == Value::from(1));
}

TEST_CASE("text_is_escaped_to_one_line", "[trace]")
{
    // a log line with a tab, a newline and a backslash is written on one line
    const char *patch = R"({"format":"hydridae.patch","version":2,"nodes":[
        {"id":1,"type":"print","args":["a"],"pos":[0,0]}],"connections":[]})";
    const Lines lines = split(run_text(patch, "1 send 1 0 \"x\\ty\"\n", 5.0));
    REQUIRE(lines[0] ==
            "1.000\tlog\t#1\ta: \"x\\\\ty\""); // the String is shown in quotes with Rust escapes
}

TEST_CASE("probes_are_parsed", "[trace]")
{
    REQUIRE(*ProbeSpec::parse("12:3") == ProbeSpec{NodeId{12}, 3});
    REQUIRE(*ProbeSpec::parse(" 12 : 3 ") == ProbeSpec{NodeId{12}, 3});
    REQUIRE_FALSE(ProbeSpec::parse("12").has_value());
    REQUIRE_FALSE(ProbeSpec::parse("a:b").has_value());
    REQUIRE_FALSE(ProbeSpec::parse("1:70000").has_value());
    REQUIRE(ProbeSpec::parse("x").error() == "`x` is not NODE:OUTLET");
}

TEST_CASE("trace refuses a bad --until and reports missing files", "[trace]")
{
    TraceOptions opts;
    opts.until_ms = -1;
    auto r = trace(nodes_std::make_registry(), Patch{}, {}, opts);
    REQUIRE_FALSE(r.has_value());
    REQUIRE(r.error().starts_with("--until "));
    auto missing = read_patch_file("/nonexistent/x.hyp");
    REQUIRE_FALSE(missing.has_value());
    REQUIRE(missing.error() == "/nonexistent/x.hyp: No such file or directory (os error 2)");
    auto m = run_trace(nodes_std::make_registry(), "/nonexistent/x.hyp", TraceOptions{});
    REQUIRE_FALSE(m.has_value());
}

TEST_CASE("an engine that does not settle is reported", "[trace]")
{
    // metro with a zero period is clamped to 100 us: it ticks 10^7 times a second of logical time
    const char *patch = R"({"format":"hydridae.patch","version":2,"nodes":[
        {"id":1,"type":"metro","args":[0],"attrs":{"autostart":true},"pos":[0,0]}],"connections":[]})";
    TraceOptions opts;
    opts.until_ms = 1e9;
    opts.max_steps = 1000; // far fewer than the 10^7 of the default: the test stays fast
    auto r = trace(nodes_std::make_registry(), *Patch::from_json_str(patch), {}, opts);
    REQUIRE_FALSE(r.has_value());
    REQUIRE(r.error().starts_with("the trace does not settle at "));
}
