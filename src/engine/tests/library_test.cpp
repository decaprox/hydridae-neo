#include <unistd.h>

#include <filesystem>
#include <fstream>

#include "catch_amalgamated.hpp"
#include "engine_test_support.hpp"
#include "hy/engine/library.hpp"

using namespace hy;
using namespace hy::test;
namespace fs = std::filesystem;
using Lines = std::vector<std::string>;

namespace {

Version V(std::string_view s)
{
    auto v = Version::parse(s);
    INFO(s);
    REQUIRE(v.has_value());
    return *v;
}
Requirement R(std::string_view s)
{
    auto r = Requirement::parse(s);
    INFO(s);
    REQUIRE(r.has_value());
    return *r;
}

/// A temporary directory removed at the end.
struct TempDir
{
    fs::path path;
    TempDir()
    {
        static int n = 0;
        path = fs::temp_directory_path() /
               ("hy_lib_test_" + std::to_string(::getpid()) + "_" + std::to_string(++n));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path operator/(std::string_view p) const { return path / std::string(p); }
};

void write(const fs::path &p, std::string_view text)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

/// A patch file of an abstraction: inlet -> inc -> outlet.
std::string abstraction_text(std::string_view description = "", std::string_view args = "")
{
    Patch p;
    p.meta.description = std::string(description);
    p.meta.args = std::string(args);
    NodeDef in("inlet");
    in.pos = {0, 0};
    NodeDef out("outlet");
    out.pos = {100, 0};
    const NodeId a = p.graph.add_node(in);
    const NodeId b = p.graph.add_node(out);
    REQUIRE(p.graph.connect(PortRef{a, 0}, PortRef{b, 0}).has_value());
    return *p.to_json_string();
}

/// An engine whose registry knows `inlet` and `outlet` (the nodes an abstraction is made of).
Registry structure_registry()
{
    Registry r;
    for (const char *name : {"inlet", "outlet"})
        r.add(NodeDoc(name, "structure", "d"),
              [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                  return Instance(std::make_unique<FnNode>(), ports_of(1, 1));
              });
    return r;
}

/// Moves the modification time forward so that a rewrite is always seen.
void touch(const fs::path &p, int seconds = 5)
{
    fs::last_write_time(p, fs::last_write_time(p) + std::chrono::seconds(seconds));
}

LibraryInfo lib(std::string name, std::string_view version,
                std::vector<std::pair<std::string, std::string_view>> requires_ = {})
{
    LibraryInfo l;
    l.name = std::move(name);
    l.version = V(version);
    for (auto &[n, r] : requires_)
        l.requires_.emplace_back(n, R(r));
    return l;
}

} // namespace

// --- versions and requirements ----------------------------------------------------------------

TEST_CASE("version: parsing and order", "[library]")
{
    REQUIRE(V("1") == Version{1, 0, 0});
    REQUIRE(V("1.2") == Version{1, 2, 0});
    REQUIRE(V("1.2.3-beta+5") == Version{1, 2, 3});
    REQUIRE(V(" 2.0 ") == Version{2, 0, 0});
    REQUIRE(V("1.10.0") > V("1.9.9"));
    REQUIRE(V("2.0.1").to_string() == "2.0.1");
    for (const char *bad : {"", "a.b", "1.2.3.4", "1..2", "-1", "1.x", ".1"}) {
        INFO(bad);
        const auto r = Version::parse(bad);
        REQUIRE_FALSE(r.has_value());
        REQUIRE(r.error() == std::string("`") + bad + "` is not a version");
    }
}

TEST_CASE("requirement: comparators", "[library]")
{
    REQUIRE(R(">=1.0, <2").matches(V("1.5.0")));
    REQUIRE_FALSE(R(">=1.0, <2").matches(V("2.0.0")));
    REQUIRE_FALSE(R(">=1.0, <2").matches(V("0.9.9")));
    REQUIRE(R("=1.2.3").matches(V("1.2.3")));
    REQUIRE_FALSE(R("=1.2.3").matches(V("1.2.4")));
    REQUIRE(R(">1").matches(V("1.0.1")));
    REQUIRE_FALSE(R(">1").matches(V("1.0.0")));
    REQUIRE(R("<=1.5").matches(V("1.5.0")));
    REQUIRE_FALSE(R("<=1.5").matches(V("1.5.1")));
    REQUIRE(R("*").matches(V("9.9.9")));
    REQUIRE(R("").matches(V("0.0.1")));
    REQUIRE(R("  ").to_string() == "*");
    REQUIRE(R(">=1.0, <2").to_string() == ">=1.0, <2");
}

TEST_CASE("requirement: caret, tilde and bare versions", "[library]")
{
    REQUIRE(R("^1.2").matches(V("1.9.0")));
    REQUIRE_FALSE(R("^1.2").matches(V("2.0.0")));
    REQUIRE_FALSE(R("^1.2").matches(V("1.1.9")));
    // 0.x: the minor version is the breaking one
    REQUIRE(R("^0.2").matches(V("0.2.9")));
    REQUIRE_FALSE(R("^0.2").matches(V("0.3.0")));
    REQUIRE(R("^0.0.3").matches(V("0.0.3")));
    REQUIRE_FALSE(R("^0.0.3").matches(V("0.0.4")));
    REQUIRE(R("~1.2.3").matches(V("1.2.9")));
    REQUIRE_FALSE(R("~1.2.3").matches(V("1.3.0")));
    // a bare version is a caret
    REQUIRE(R("1.2").matches(V("1.4.0")));
    REQUIRE_FALSE(R("1.2").matches(V("2.0.0")));
    REQUIRE_FALSE(Requirement::parse(">=x").has_value());
    REQUIRE_FALSE(Requirement::parse("^").has_value());
}

// --- manifests --------------------------------------------------------------------------------

TEST_CASE("manifest: fields, defaults and typos", "[library]")
{
    auto m = Manifest::parse(R"(
        name = "filters"
        version = "1.2.0"
        description = "Smoothing"
        requires = ["base >=1.0, <2", "util ^0.3", "plain"]
    )",
                             "dir");
    REQUIRE(m.has_value());
    REQUIRE(m->name == "filters");
    REQUIRE(m->version == Version{1, 2, 0});
    REQUIRE(m->description == "Smoothing");
    REQUIRE(m->requires_.size() == 3);
    REQUIRE(m->requires_[0].first == "base");
    REQUIRE(m->requires_[0].second.matches(V("1.1.0")));
    REQUIRE(m->requires_[2].second.matches(V("5.0.0"))); // no requirement = any

    m = Manifest::parse("", "mydir");
    REQUIRE(m.has_value());
    REQUIRE(m->name == "mydir");
    REQUIRE(m->version == Version{});

    // typos are errors, not silently ignored
    const auto typo = Manifest::parse("verison = \"1\"", "d");
    REQUIRE_FALSE(typo.has_value());
    REQUIRE(typo.error().starts_with("unknown field `verison`"));
    REQUIRE_FALSE(Manifest::parse("version = \"x\"", "d").has_value());
    REQUIRE_FALSE(Manifest::parse("version = 3", "d").has_value());
    REQUIRE_FALSE(Manifest::parse("requires = [\"a >=?\"]", "d").has_value());
    REQUIRE_FALSE(Manifest::parse("requires = [\"\"]", "d").has_value());
    REQUIRE_FALSE(Manifest::parse("requires = \"a\"", "d").has_value());
    REQUIRE_FALSE(Manifest::parse("name = ", "d").has_value()); // not TOML
}

// --- resolution -------------------------------------------------------------------------------

TEST_CASE("resolve: missing and incompatible requirements disable a library and its dependents",
          "[library]")
{
    std::vector<LibraryInfo> libs{
        lib("base", "0.9.0"),
        lib("filters", "1.0.0", {{"base", ">=1.0"}}),
        lib("app", "1.0.0", {{"filters", "*"}}),
        lib("lonely", "1.0.0", {{"ghost", "*"}}),
        lib("fine", "1.0.0", {{"base", "^0.9"}}),
    };
    REQUIRE(resolve_libraries(libs).empty());
    const auto why = [&](std::string_view n) {
        return std::ranges::find(libs, n, &LibraryInfo::name)->disabled;
    };
    REQUIRE_FALSE(why("base").has_value());
    REQUIRE(*why("filters") == "requires `base >=1.0`, found version 0.9.0");
    REQUIRE(*why("app") == "requires `filters`, which is not loaded");
    REQUIRE(*why("lonely") == "requires `ghost *`, which is not installed");
    REQUIRE_FALSE(why("fine").has_value());
}

TEST_CASE("resolve: dependency cycles are reported and only their members disabled", "[library]")
{
    std::vector<LibraryInfo> libs{lib("a", "1.0.0", {{"b", "*"}}), lib("b", "1.0.0", {{"c", "*"}}),
                                  lib("c", "1.0.0", {{"a", "*"}}), lib("free", "1.0.0")};
    const auto problems = resolve_libraries(libs);
    REQUIRE(problems == Lines{"libraries require each other: a, b, c"});
    for (int i = 0; i < 3; ++i)
        REQUIRE(*libs[static_cast<std::size_t>(i)].disabled == "is part of a dependency cycle");
    REQUIRE_FALSE(libs[3].disabled.has_value());
}

TEST_CASE("resolve: the first library of a name wins", "[library]")
{
    std::vector<LibraryInfo> libs{lib("x", "1.0.0"), lib("x", "2.0.0")};
    resolve_libraries(libs);
    REQUIRE_FALSE(libs[0].disabled.has_value());
    REQUIRE(*libs[1].disabled == "another library `x` earlier in the search path shadows it");
}

TEST_CASE("type names follow the path", "[library]")
{
    REQUIRE(library_type_name(std::nullopt, "/libs", "/libs/avg.hyp") == "avg");
    REQUIRE(library_type_name(std::nullopt, "/libs", "/libs/dsp/avg.hyp") == "dsp/avg");
    REQUIRE(library_type_name("filters", "/libs/filters-dir", "/libs/filters-dir/sub/avg.hyp") ==
            "filters/sub/avg");
}

// --- scanning and registering -----------------------------------------------------------------

TEST_CASE("load: files, namespaces and libraries become node types", "[library][scan]")
{
    TempDir d;
    write(d / "plain.hyp", abstraction_text("A plain one.", "<x>"));
    write(d / "_private.hyp", abstraction_text());
    write(d / "ns" / "inner.hyp", abstraction_text());
    write(d / "ns" / "_hidden.hyp", abstraction_text());
    write(d / "notes.txt", "not a patch");
    write(d / "mylib" / "hylib.toml",
          "name = \"mathy\"\nversion = \"1.2.0\"\ndescription = \"d\"\n");
    write(d / "mylib" / "up.hyp", abstraction_text());
    write(d / "mylib" / "sub" / "down.hyp", abstraction_text("Down."));

    Registry r;
    auto [libs, problems] = Libraries::load(r, {d.path});
    REQUIRE(problems.empty());
    REQUIRE(libs.types() ==
            std::vector<std::string>{"mathy/sub/down", "mathy/up", "ns/inner", "plain"});
    REQUIRE(r.get("_private") == nullptr);
    REQUIRE(r.get("ns/_hidden") == nullptr);

    const NodeDoc &doc = r.get("plain")->doc();
    REQUIRE(doc.category == "abstraction");
    REQUIRE(doc.description == "A plain one.");
    REQUIRE(doc.args == "<x>");
    REQUIRE(r.get("ns/inner")->doc().description ==
            "abstraction from " + (d / "ns" / "inner.hyp").string());
    REQUIRE(r.get("mathy/up")->doc().category == "mathy");
    REQUIRE(r.get("mathy/sub/down")->doc().description == "Down.");

    REQUIRE(libs.libraries().size() == 1);
    const LibraryInfo &l = libs.libraries()[0];
    REQUIRE(l.name == "mathy");
    REQUIRE(l.version == Version{1, 2, 0});
    REQUIRE(l.abstractions == std::vector<std::string>{"mathy/sub/down", "mathy/up"});
    REQUIRE_FALSE(l.disabled.has_value());

    // an abstraction creates a proxy with the ports of its graph
    auto inst = r.get("plain")->create({}, {});
    REQUIRE(inst.has_value());
    REQUIRE(inst->ports.inlets.size() == 1);
    REQUIRE(inst->ports.outlets.size() == 1);
    REQUIRE(inst->subpatch.has_value());
}

TEST_CASE("load: problems are reported and everything else still loads", "[library][scan]")
{
    TempDir d;
    write(d / "good.hyp", abstraction_text());
    write(d / "broken.hyp", "{ not json");
    write(d / "taken.hyp", abstraction_text());
    write(d / "bad_manifest" / "hylib.toml", "oops = 1\n");
    write(d / "bad_manifest" / "x.hyp", abstraction_text());
    write(d / "needy" / "hylib.toml", "requires = [\"ghost >=1\"]\n");
    write(d / "needy" / "n.hyp", abstraction_text());

    Registry r;
    r.add(NodeDoc("taken", "builtin", "d"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Proxy>(Ports());
          });
    auto [libs, problems] = Libraries::load(r, {d.path});
    REQUIRE(libs.types() == std::vector<std::string>{"good"});
    // the built-in node keeps its name
    REQUIRE(r.get("taken")->doc().category == "builtin");

    const auto has = [&](std::string_view needle) {
        return std::ranges::any_of(
            problems, [&](const std::string &p) { return p.find(needle) != std::string::npos; });
    };
    REQUIRE(has((d / "broken.hyp").string() + ": invalid JSON"));
    REQUIRE(has((d / "taken.hyp").string() +
                ": `taken` is the name of an existing node type and is skipped"));
    REQUIRE(has((d / "bad_manifest" / "hylib.toml").string() + ": unknown field `oops`"));
    REQUIRE(has("library `needy` is not loaded: requires `ghost >=1`, which is not installed"));
    REQUIRE(problems.size() == 4);
}

TEST_CASE("load: a name defined twice keeps the earlier file; missing directory is a problem",
          "[library][scan]")
{
    TempDir a, b;
    write(a / "dup.hyp", abstraction_text("first"));
    write(b / "dup.hyp", abstraction_text("second"));
    Registry r;
    auto [libs, problems] = Libraries::load(r, {a.path, b.path, a / "nowhere"});
    REQUIRE(r.get("dup")->doc().description == "first");
    REQUIRE(problems.size() == 2);
    // in the order found: the scan reports the missing directory as it meets it
    REQUIRE(problems[0] == (a / "nowhere").string() + ": cannot read the library directory");
    REQUIRE(problems[1] ==
            (b / "dup.hyp").string() + ": `dup` is already defined by an earlier file");
}

TEST_CASE("load: the example library of the repository", "[library][scan][corpus]")
{
    Registry r;
    auto [libs, problems] = Libraries::load(r, {fs::path(HY_SOURCE_DIR) / "examples" / "libs"});
    REQUIRE(problems.empty());
    REQUIRE(libs.libraries().size() == 1);
    REQUIRE(libs.libraries()[0].name == "mathx");
    REQUIRE(libs.libraries()[0].version == Version{0, 2, 0});
    REQUIRE(libs.types() == std::vector<std::string>{"mathx/scale-offset", "mathx/tally"});
    REQUIRE(r.get("mathx/tally")->doc().category == "mathx");
}

// --- hot reload -------------------------------------------------------------------------------

TEST_CASE("reload: changed files are re-registered and their nodes recreated", "[library][reload]")
{
    TempDir d;
    write(d / "one.hyp", abstraction_text("v1"));
    write(d / "two.hyp", abstraction_text());
    Engine e(structure_registry());
    auto [libs, problems] = Libraries::load(e.registry(), {d.path});
    REQUIRE(problems.empty());
    REQUIRE_FALSE(libs.changed());

    const NodeId n1 = *e.add_node_text("one");
    const NodeId n2 = *e.add_node_text("two");
    const std::uint32_t hidden_one = e.visible_id(n1, NodeId{1})->v;
    REQUIRE(e.node_error(n1) == nullptr);

    // nothing changed: nothing happens
    REQUIRE(libs.reload_changed(e).empty());

    // change `one`: a third node inside
    {
        Patch p = *Patch::from_json_str(abstraction_text("v2"));
        p.graph.add_node(NodeDef("inlet"));
        write(d / "one.hyp", *p.to_json_string());
        touch(d / "one.hyp");
    }
    REQUIRE(libs.changed());
    const auto log = libs.reload_changed(e);
    REQUIRE(log == Lines{"reloaded abstractions: one (1 node(s) recreated)"});
    REQUIRE(e.registry().get("one")->doc().description == "v2");
    REQUIRE(e.ports(n1)->inlets.size() == 2);              // the new inlet node shows up as a port
    REQUIRE(e.visible_id(n1, NodeId{1})->v == hidden_one); // the inner ids are stable
    REQUIRE(e.ports(n2) != nullptr);
    REQUIRE_FALSE(libs.changed());
}

TEST_CASE("reload: a removed file unregisters the type; its nodes become stubs",
          "[library][reload]")
{
    TempDir d;
    write(d / "gone.hyp", abstraction_text());
    write(d / "stays.hyp", abstraction_text());
    Engine e(structure_registry());
    auto [libs, problems] = Libraries::load(e.registry(), {d.path});
    const NodeId n = *e.add_node_text("gone");
    const NodeId s = *e.add_node_text("stays");
    fs::remove(d / "gone.hyp");
    REQUIRE(libs.changed());
    const auto log = libs.reload_changed(e);
    REQUIRE(log == Lines{"abstraction `gone` removed",
                         "reloaded abstractions: gone (1 node(s) recreated)"});
    REQUIRE(e.registry().get("gone") == nullptr);
    REQUIRE(*e.node_error(n) == "unknown node type `gone`");
    REQUIRE(e.node_error(s) == nullptr);
    REQUIRE(libs.types() == std::vector<std::string>{"stays"});
}

TEST_CASE("reload: a new file appears; a changed manifest reloads the library", "[library][reload]")
{
    TempDir d;
    write(d / "lib" / "hylib.toml", "name = \"l\"\nversion = \"1.0.0\"\n");
    write(d / "lib" / "a.hyp", abstraction_text());
    Engine e(structure_registry());
    auto [libs, problems] = Libraries::load(e.registry(), {d.path});
    REQUIRE(libs.types() == std::vector<std::string>{"l/a"});

    write(d / "lib" / "b.hyp", abstraction_text());
    auto log = libs.reload_changed(e);
    REQUIRE(log == Lines{"reloaded abstractions: l/b (0 node(s) recreated)"});
    REQUIRE(libs.types() == std::vector<std::string>{"l/a", "l/b"});

    // a manifest change makes everything of the library count as touched
    write(d / "lib" / "hylib.toml", "name = \"l\"\nversion = \"1.1.0\"\n");
    touch(d / "lib" / "hylib.toml");
    log = libs.reload_changed(e);
    REQUIRE(log == Lines{"reloaded abstractions: l/a, l/b (0 node(s) recreated)"});
    REQUIRE(libs.libraries()[0].version == Version{1, 1, 0});
}

TEST_CASE("reload: a file that becomes broken is reported and keeps working until fixed",
          "[library][reload]")
{
    TempDir d;
    write(d / "x.hyp", abstraction_text());
    Engine e(structure_registry());
    auto [libs, problems] = Libraries::load(e.registry(), {d.path});
    const NodeId n = *e.add_node_text("x");
    write(d / "x.hyp", "garbage");
    touch(d / "x.hyp");
    const auto log = libs.reload_changed(e);
    REQUIRE(std::ranges::any_of(log, [](const std::string &l) {
        return l.starts_with("libraries: ") && l.find("invalid JSON") != std::string::npos;
    }));
    REQUIRE(std::ranges::any_of(
        log, [](const std::string &l) { return l == "abstraction `x` removed"; }));
    REQUIRE(*e.node_error(n) == "unknown node type `x`");
}
