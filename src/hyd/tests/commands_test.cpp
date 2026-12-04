// check, fmt, libs and list-nodes (the process-free parts; the binary itself is exercised by
// tests/cli.sh).
#include <filesystem>
#include <fstream>

#include "catch_amalgamated.hpp"
#include "commands.hpp"
#include "hy/core/patch.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::hyd;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const char *name)
{
    const fs::path dir = fs::temp_directory_path() / ("hyd-commands-" + std::string(name));
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

void write(const fs::path &p, std::string_view text)
{
    std::ofstream(p, std::ios::binary) << text;
}

std::string read(const fs::path &p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

const char *good = R"({"format":"hydridae.patch","version":2,"nodes":[
    {"id":1,"type":"metro","args":[100],"pos":[0,0]},
    {"id":2,"type":"print","args":["p"],"pos":[0,40]}],
    "connections":[{"from":[1,0],"to":[2,0],"order":0}]})";

} // namespace

TEST_CASE("check reports ok, problems and unreadable files", "[hyd][cli]")
{
    const fs::path dir = scratch("check");
    write(dir / "good.hyp", good);
    auto r = check(nodes_std::make_registry(), dir / "good.hyp");
    REQUIRE(r.has_value());
    REQUIRE(r->ok);
    REQUIRE(r->out == (dir / "good.hyp").string() + ": ok (2 nodes, 1 connections)\n");

    write(dir / "bad.hyp", R"({"format":"hydridae.patch","version":2,"nodes":[
        {"id":1,"type":"nonesuch","pos":[0,0]}],"connections":[]})");
    r = check(nodes_std::make_registry(), dir / "bad.hyp");
    REQUIRE(r.has_value());
    REQUIRE_FALSE(r->ok);
    REQUIRE(r->out.starts_with((dir / "bad.hyp").string() + ": "));
    REQUIRE(r->out.contains("nonesuch"));

    const auto missing = check(nodes_std::make_registry(), dir / "nope.hyp");
    REQUIRE_FALSE(missing.has_value());
    REQUIRE(missing.error().contains("No such file or directory"));

    write(dir / "junk.hyp", "not json");
    REQUIRE_FALSE(check(nodes_std::make_registry(), dir / "junk.hyp").has_value());
}

TEST_CASE("fmt rewrites to the canonical form and --check does not touch the file", "[hyd][cli]")
{
    const fs::path dir = scratch("fmt");
    write(dir / "p.hyp", good); // not in canonical layout
    const std::string before = read(dir / "p.hyp");

    auto r = fmt(dir / "p.hyp", true);
    REQUIRE(r.has_value());
    REQUIRE_FALSE(r->ok);
    REQUIRE(r->out == (dir / "p.hyp").string() + ": not canonical\n");
    REQUIRE(read(dir / "p.hyp") == before);

    r = fmt(dir / "p.hyp", false);
    REQUIRE(r.has_value());
    REQUIRE(r->ok);
    REQUIRE(r->out == (dir / "p.hyp").string() + ": rewritten\n");
    REQUIRE(read(dir / "p.hyp") != before);

    // canonical now: silent, in both modes
    for (const bool only_check : {true, false}) {
        r = fmt(dir / "p.hyp", only_check);
        REQUIRE(r.has_value());
        REQUIRE(r->ok);
        REQUIRE(r->out.empty());
    }
    // the content is the same patch
    REQUIRE(Patch::from_json_str(read(dir / "p.hyp"))->graph.size() == 2);
}

TEST_CASE("libs describes the search path and the libraries", "[hyd][cli]")
{
    REQUIRE(describe_libs({}).starts_with("no library directories: use --lib DIR"));

    const fs::path dir = scratch("libs");
    fs::create_directories(dir / "lib");
    write(dir / "lib" / "hylib.toml",
          "name = \"mine\"\nversion = \"1.2.3\"\ndescription = \"x\"\n");
    write(dir / "lib" / "twice.hyp", R"({"format":"hydridae.patch","version":2,"nodes":[
        {"id":1,"type":"inlet","pos":[0,0]},{"id":2,"type":"outlet","pos":[0,40]}],
        "connections":[{"from":[1,0],"to":[2,0],"order":0}]})");
    const std::string text = describe_libs({dir});
    REQUIRE(text.starts_with("search path:\n  " + dir.string() + "\n"));
    REQUIRE(text.contains("\nlibrary mine 1.2.3 - x\n"));
    REQUIRE(text.contains("  mine/twice\n"));
}

TEST_CASE("list-nodes groups by category and filters", "[hyd][cli]")
{
    const Registry reg = nodes_std::make_registry();
    const std::string all = list_nodes(reg, std::nullopt);
    REQUIRE(all.contains("\n[math]\n"));
    REQUIRE(all.contains("\n[ui]\n"));
    REQUIRE(all.contains("  toggle (tgl)\n      On/off switch."));
    REQUIRE(all.contains("  chart [series=1] [@keep span|all]\n"));

    const std::string ui = list_nodes(reg, "ui");
    REQUIRE(ui.contains("[ui]"));
    REQUIRE_FALSE(ui.contains("[math]"));
    REQUIRE(list_nodes(reg, "nonesuch").empty());
}
