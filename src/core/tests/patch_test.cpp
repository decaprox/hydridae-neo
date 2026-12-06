#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/core/patch.hpp"

using namespace hy;

namespace {

const std::string sample = R"({
  "format": "hydridae.patch",
  "version": 2,
  "meta": {
    "name": "demo",
    "description": "",
    "saved_with": "0.1.0"
  },
  "nodes": [
    {
      "id": 1,
      "type": "metro",
      "args": [
        500
      ],
      "attrs": {
        "autostart": true
      },
      "pos": [
        40.0,
        40.0
      ]
    },
    {
      "id": 3,
      "type": "print",
      "args": [
        "tick",
        0.5
      ],
      "pos": [
        40.0,
        100.0
      ],
      "panel": {
        "pos": [
          10.0,
          10.0
        ],
        "size": [
          160.0,
          40.0
        ]
      }
    }
  ],
  "connections": [
    {
      "from": [
        1,
        0
      ],
      "to": [
        3,
        0
      ],
      "order": 0
    }
  ]
}
)";

std::string replace(std::string s, std::string_view from, std::string_view to)
{
    const auto pos = s.find(from);
    REQUIRE(pos != std::string::npos); // the fixture changed
    s.replace(pos, from.size(), to);
    return s;
}

Patch load(const std::string &s)
{
    auto p = Patch::from_json_str(s);
    INFO((p ? "" : p.error().message));
    REQUIRE(p.has_value());
    return *p;
}

std::string save(const Patch &p)
{
    auto s = p.to_json_string();
    INFO((s ? "" : s.error().message));
    REQUIRE(s.has_value());
    return *s;
}

PortRef P(NodeId n, std::uint16_t port = 0)
{
    return PortRef{n, port};
}

} // namespace

TEST_CASE("patch: byte-identical round trip of the ADR-0004 sample", "[patch]")
{
    REQUIRE(save(load(sample)) == sample);
}

TEST_CASE("patch: values and ids are loaded", "[patch]")
{
    const Patch p = load(sample);
    REQUIRE(p.meta.name == "demo");
    REQUIRE(p.meta.saved_with == "0.1.0");
    const NodeDef *print = p.graph.node(NodeId{3});
    REQUIRE(print != nullptr);
    REQUIRE(print->args == std::vector<Value>{Value::symbol("tick"), Value::from(0.5)});
    REQUIRE(p.graph.node(NodeId{1})->args == std::vector<Value>{Value::from(500)});
    REQUIRE(p.graph.node(NodeId{1})->attrs.at("autostart") == Value::from(true));
    REQUIRE(print->panel.has_value());
    REQUIRE(print->panel->size == std::array<float, 2>{160.0f, 40.0f});
    // next id continues after the highest loaded one
    Graph g = p.graph;
    REQUIRE(g.add_node(NodeDef("x")) == NodeId{4});
}

TEST_CASE("patch: canonical order on save", "[patch]")
{
    Patch p;
    const NodeId a = p.graph.add_node(NodeDef("a"));
    const NodeId b = p.graph.add_node(NodeDef("b"));
    const NodeId c = p.graph.add_node(NodeDef("c"));
    REQUIRE(p.graph.connect(P(b), P(c)).has_value());
    REQUIRE(p.graph.connect(P(a), P(c)).has_value());
    const std::string s = save(p);
    REQUIRE(save(load(s)) == s);
    const auto first = s.find("\"from\": [\n        1");
    const auto second = s.find("\"from\": [\n        2");
    REQUIRE(first != std::string::npos);
    REQUIRE(second != std::string::npos);
    REQUIRE(first < second);
}

TEST_CASE("patch: empty patch layout", "[patch]")
{
    const std::string expect = "{\n"
                               "  \"format\": \"hydridae.patch\",\n"
                               "  \"version\": 2,\n"
                               "  \"meta\": {\n"
                               "    \"name\": \"\",\n"
                               "    \"description\": \"\",\n"
                               "    \"saved_with\": \"\"\n"
                               "  },\n"
                               "  \"nodes\": [],\n"
                               "  \"connections\": []\n"
                               "}\n";
    REQUIRE(save(Patch{}) == expect);
    REQUIRE(save(load(expect)) == expect);
    // Fields that have defaults may be absent in the file
    REQUIRE(save(load(R"({"format":"hydridae.patch","version":2})")) == expect);
}

TEST_CASE("patch: rejects newer and foreign files", "[patch]")
{
    const auto newer = Patch::from_json_str(replace(sample, "\"version\": 2", "\"version\": 99"));
    REQUIRE_FALSE(newer.has_value());
    REQUIRE(newer.error().kind == PatchError::Kind::TooNew);
    REQUIRE(newer.error().found == 99);
    REQUIRE(newer.error().message == "patch version 99 is newer than supported version 2");

    const auto foreign = Patch::from_json_str(R"({"version": 1})");
    REQUIRE(foreign.error().kind == PatchError::Kind::WrongFormat);
    REQUIRE(foreign.error().message == "not a hydridae patch (format field is None)");
    const auto other = Patch::from_json_str(R"({"format": "x\ny", "version": 1})");
    REQUIRE(other.error().message == "not a hydridae patch (format field is Some(\"x\\ny\"))");
    REQUIRE(Patch::from_json_str("[]").error().kind == PatchError::Kind::WrongFormat);
    REQUIRE(Patch::from_json_str(R"({"format": 5})").error().kind == PatchError::Kind::WrongFormat);

    for (const char *v : {"", ",\"version\":0", ",\"version\":-1", ",\"version\":2.0",
                          ",\"version\":\"2\"", ",\"version\":null", ",\"version\":1e0"}) {
        INFO(v);
        const auto r = Patch::from_json_str(std::string(R"({"format":"hydridae.patch")") + v + "}");
        REQUIRE_FALSE(r.has_value());
        REQUIRE(r.error().kind == PatchError::Kind::NoVersion);
        REQUIRE(r.error().message == "missing or invalid `version`");
    }
    // The version is checked before the structure: no guessing about a newer file
    const auto n2 =
        Patch::from_json_str(R"({"format":"hydridae.patch","version":3,"brand_new_field":1})");
    REQUIRE(n2.error().kind == PatchError::Kind::TooNew);
}

TEST_CASE("patch: version 1 files load and are saved as version 2", "[patch][migration]")
{
    const std::string v1 = replace(sample, "\"version\": 2", "\"version\": 1");
    REQUIRE(save(load(v1)) == sample);
}

TEST_CASE("patch: invalid JSON", "[patch]")
{
    for (const char *bad : {"", "{", "{\"format\":}", "nope", "{} {}"}) {
        INFO(bad);
        const auto r = Patch::from_json_str(bad);
        REQUIRE_FALSE(r.has_value());
    }
    REQUIRE(Patch::from_json_str("{").error().kind == PatchError::Kind::Json);
    REQUIRE(Patch::from_json_str("{").error().message.starts_with("invalid JSON: "));
}

TEST_CASE("patch: unknown fields are errors", "[patch]")
{
    const auto bad = [](const std::string &s) {
        const auto r = Patch::from_json_str(s);
        REQUIRE_FALSE(r.has_value());
        REQUIRE(r.error().kind == PatchError::Kind::Json);
        return r.error().message;
    };
    // typo in a node
    REQUIRE(bad(replace(sample, "\"pos\": [\n        40.0,\n        40.0",
                        "\"poz\": [\n        40.0,\n        40.0"))
                .find("unknown field `poz`") != std::string::npos);
    // top level, meta, connection
    bad(replace(sample, "\"version\": 2,", "\"version\": 2, \"extra\": 1,"));
    bad(replace(sample, "\"name\": \"demo\"", "\"name\": \"demo\", \"extra\": 1"));
    bad(replace(sample, "\"order\": 0", "\"order\": 0, \"extra\": 1"));
    // patch-level panel and subpatch
    bad(R"({"format":"hydridae.patch","version":2,"panel":{"size":[1,2],"extra":1}})");
    bad(R"({"format":"hydridae.patch","version":2,"nodes":[{"id":1,"type":"p","pos":[0,0],"patch":{"extra":1}}]})");
}

TEST_CASE("patch: required fields and types", "[patch]")
{
    const auto node = [](const std::string &body) {
        return Patch::from_json_str(R"({"format":"hydridae.patch","version":2,"nodes":[)" + body +
                                    "]}");
    };
    REQUIRE(node(R"({"id":1,"type":"a","pos":[0,0]})").has_value());
    REQUIRE_FALSE(node(R"({"type":"a","pos":[0,0]})").has_value()); // no id
    REQUIRE_FALSE(node(R"({"id":1,"pos":[0,0]})").has_value());     // no type
    REQUIRE_FALSE(node(R"({"id":1,"type":"a"})").has_value());      // no pos
    REQUIRE_FALSE(node(R"({"id":-1,"type":"a","pos":[0,0]})").has_value());
    REQUIRE_FALSE(node(R"({"id":1.0,"type":"a","pos":[0,0]})").has_value());
    REQUIRE_FALSE(node(R"({"id":4294967296,"type":"a","pos":[0,0]})").has_value());
    REQUIRE(node(R"({"id":4294967295,"type":"a","pos":[0,0]})").has_value());
    REQUIRE_FALSE(node(R"({"id":1,"type":5,"pos":[0,0]})").has_value());
    REQUIRE_FALSE(node(R"({"id":1,"type":"a","pos":[0]})").has_value());
    REQUIRE_FALSE(node(R"({"id":1,"type":"a","pos":[0,0,0]})").has_value());
    REQUIRE_FALSE(node(R"({"id":1,"type":"a","pos":["x",0]})").has_value());
    REQUIRE_FALSE(node(R"({"id":1,"type":"a","pos":[0,0],"args":{}})").has_value());
    REQUIRE_FALSE(node(R"({"id":1,"type":"a","pos":[0,0],"attrs":[]})").has_value());
    REQUIRE_FALSE(node(R"({"id":1,"type":"a","pos":[0,0],"panel":{"pos":[0,0]}})").has_value());
    // A node panel ignores unknown fields (PanelPlacement has no deny_unknown_fields in Rust)
    REQUIRE(node(R"({"id":1,"type":"a","pos":[0,0],"panel":{"pos":[0,0],"size":[1,1],"x":1}})")
                .has_value());
    // Unknown node *types* are fine; args and attrs are kept as is
    const Patch p = load(R"({"format":"hydridae.patch","version":2,"nodes":[
        {"id":1,"type":"no_such_node","args":[1,1.0,"s",null,[2],{"k":true}],"attrs":{"z":1,"a":[]},"pos":[1,2]}]})");
    const NodeDef *n = p.graph.node(NodeId{1});
    REQUIRE(n->ty == "no_such_node");
    REQUIRE(n->args.size() == 6);
    REQUIRE(n->args[0] == Value::from(1));
    REQUIRE(n->args[1] == Value::from(1.0));

    const auto conn = [](const std::string &c) {
        return Patch::from_json_str(
            R"({"format":"hydridae.patch","version":2,"nodes":[{"id":1,"type":"a","pos":[0,0]}],"connections":[)" +
            c + "]}");
    };
    REQUIRE(conn(R"({"from":[1,0],"to":[1,1],"order":0})").has_value());
    REQUIRE_FALSE(conn(R"({"from":[1,0],"to":[1,1]})").has_value());
    REQUIRE_FALSE(conn(R"({"from":[1],"to":[1,1],"order":0})").has_value());
    REQUIRE_FALSE(conn(R"({"from":[1,65536],"to":[1,1],"order":0})").has_value());
    REQUIRE(conn(R"({"from":[1,65535],"to":[1,1],"order":0})").has_value());
    REQUIRE_FALSE(conn(R"({"from":{"node":1,"port":0},"to":[1,1],"order":0})").has_value());
}

TEST_CASE("patch: graph errors on load", "[patch]")
{
    const std::string header = R"({"format":"hydridae.patch","version":2,)";
    const auto r1 =
        Patch::from_json_str(replace(sample, "\"to\": [\n        3,", "\"to\": [\n        7,"));
    REQUIRE(r1.error().kind == PatchError::Kind::Graph);
    REQUIRE(r1.error().message == "graph error: no node #7");
    const auto dupn = Patch::from_json_str(
        header + R"("nodes":[{"id":2,"type":"a","pos":[0,0]},{"id":2,"type":"b","pos":[0,0]}]})");
    REQUIRE(dupn.error().message == "graph error: node #2 already exists");
    const auto dupc =
        Patch::from_json_str(header + R"("nodes":[{"id":1,"type":"a","pos":[0,0]}],"connections":[
            {"from":[1,0],"to":[1,1],"order":0},{"from":[1,0],"to":[1,1],"order":1}]})");
    REQUIRE(dupc.error().message == "graph error: connection already exists");
}

TEST_CASE("patch: subpatches round trip and nest", "[patch][sub]")
{
    Graph inner;
    const NodeId i = inner.add_node(NodeDef("inlet"));
    const NodeId o = inner.add_node(NodeDef("outlet"));
    REQUIRE(inner.connect(P(i), P(o)).has_value());
    NodeDef mid("p", {Value::symbol("deep")});
    Graph deepest;
    deepest.add_node(NodeDef("print"));
    mid.sub = std::make_shared<const Graph>(deepest);
    inner.add_node(mid);
    NodeDef outer("p", {Value::symbol("twice")});
    outer.sub = std::make_shared<const Graph>(inner);
    Patch p;
    p.graph.add_node(outer);

    const std::string text = save(p);
    REQUIRE(text.find("\"patch\"") != std::string::npos);
    const Patch back = load(text);
    REQUIRE(back.graph == p.graph);
    REQUIRE(save(back) == text);
}

TEST_CASE("patch: a subpatch is checked like the patch", "[patch][sub]")
{
    Graph inner;
    inner.add_node(NodeDef("a"));
    NodeDef n("p");
    n.sub = std::make_shared<const Graph>(inner);
    Patch p;
    p.graph.add_node(n);
    const std::string text = save(p);
    const std::string bad =
        replace(text, "\"connections\": []\n      }",
                "\"connections\": [{\"from\": [1, 0], \"to\": [9, 0], \"order\": 0}]\n      }");
    const auto r = Patch::from_json_str(bad);
    REQUIRE_FALSE(r.has_value());
    REQUIRE(r.error().message == "graph error: no node #9");
}

TEST_CASE("patch: meta.args is kept and omitted when empty", "[patch]")
{
    Patch p;
    REQUIRE(save(p).find("\"args\"") == std::string::npos);
    p.meta.args = "<size> [gain]";
    const std::string s = save(p);
    REQUIRE(s.find("\"args\": \"<size> [gain]\"") != std::string::npos);
    REQUIRE(load(s).meta.args == "<size> [gain]");
}

TEST_CASE("patch: patch-level panel", "[patch]")
{
    Patch p;
    p.panel = PanelSettings{{800.0f, 600.5f}};
    const std::string s = save(p);
    REQUIRE(
        s.ends_with("  \"panel\": {\n    \"size\": [\n      800.0,\n      600.5\n    ]\n  }\n}\n"));
    REQUIRE(load(s).panel == p.panel);
}

TEST_CASE("patch: f32 coordinates are written like serde_json", "[patch][f32]")
{
    Patch p;
    NodeDef d("a");
    d.pos = {16777217.0f, 0.1f};
    d.panel = PanelPlacement{{1e-5f, 3.4e38f}, {1e13f, 1e-7f}};
    p.graph.add_node(d);
    const std::string s = save(p);
    for (const char *want : {"16777216.0", "0.1", "0.00001", "3.4e+38", "1e+13", "1e-7"})
        REQUIRE(s.find(std::string("        ") + want) != std::string::npos);
    REQUIRE(save(load(s)) == s);
    // On reading, a double is rounded to f32 once
    const Patch q = load(R"({"format":"hydridae.patch","version":2,"nodes":[
        {"id":1,"type":"a","pos":[16777217,0.1]}]})");
    REQUIRE(q.graph.node(NodeId{1})->pos == std::array<float, 2>{16777216.0f, 0.1f});
}

TEST_CASE("patch: NaN and infinity cannot be saved", "[patch][f32]")
{
    for (const float bad : {std::nanf(""), std::numeric_limits<float>::infinity()}) {
        Patch p;
        NodeDef d("a");
        d.pos = {bad, 0.0f};
        p.graph.add_node(d);
        const auto r = p.to_json_string();
        REQUIRE_FALSE(r.has_value());
        REQUIRE(r.error().kind == PatchError::Kind::NotSerializable);
    }
    Patch p;
    NodeDef d("a", {Value::from(std::nan(""))});
    p.graph.add_node(d);
    const auto r = p.to_json_string();
    REQUIRE_FALSE(r.has_value());
    REQUIRE(r.error().message == "value of type `non-finite float` cannot be stored in a patch");

    Patch q;
    NodeDef e("a");
    e.attrs["v"] = Value::quantity(1.0, Symbol::intern("V"));
    q.graph.add_node(e);
    REQUIRE(q.to_json_string().error().message ==
            "value of type `quantity` cannot be stored in a patch");
}

TEST_CASE("patch: nested values in args and attrs use the pretty layout", "[patch]")
{
    Patch p;
    NodeDef d("a", {Value::list({Value::from(1), Value::from(2.0)}), Value::list({}),
                    Value::dict({{Symbol::intern("k"), Value::bang()}})});
    d.attrs["code"] = Value::list({Value::symbol("line1"), Value::string("line \"2\"\n")});
    p.graph.add_node(d);
    const std::string s = save(p);
    REQUIRE(
        s.find(
            "      \"args\": [\n        [\n          1,\n          2.0\n        ],\n        [],\n"
            "        {\n          \"k\": null\n        }\n      ],\n") != std::string::npos);
    REQUIRE(
        s.find("\"code\": [\n          \"line1\",\n          \"line \\\"2\\\"\\n\"\n        ]") !=
        std::string::npos);
    // Strings come back as Symbols, so the second save equals the first
    REQUIRE(save(load(s)) == s);
}

TEST_CASE("patch: deeply nested subpatches are refused, not a stack overflow", "[patch][sub]")
{
    std::string text = R"({"format":"hydridae.patch","version":2,"nodes":[)";
    const int depth = 200;
    for (int i = 0; i < depth; ++i)
        text += R"({"id":1,"type":"p","pos":[0,0],"patch":{"nodes":[)";
    for (int i = 0; i < depth; ++i)
        text += "]}}";
    text += "]}";
    REQUIRE_FALSE(Patch::from_json_str(text).has_value());
}

TEST_CASE("patch: the whole corpus of examples round-trips byte for byte", "[patch][corpus]")
{
    namespace fs = std::filesystem;
    const fs::path root = fs::path(HY_SOURCE_DIR) / "examples";
    REQUIRE(fs::exists(root));
    std::vector<fs::path> files;
    for (const auto &e : fs::recursive_directory_iterator(root))
        if (e.is_regular_file() && e.path().extension() == ".hyp")
            files.push_back(e.path());
    std::ranges::sort(files);
    REQUIRE(files.size() >= 100);
    for (const fs::path &f : files) {
        std::ifstream in(f, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        std::string text = ss.str();
        INFO(f.string());
        auto p = Patch::from_json_str(text);
        INFO((p ? "" : p.error().message));
        REQUIRE(p.has_value());
        // A version 1 file is saved as version 2; nothing else may change
        const std::string v1 = "\"version\": 1,";
        if (const auto pos = text.find(v1); pos != std::string::npos && pos < 60)
            text.replace(pos, v1.size(), "\"version\": 2,");
        const auto out = p->to_json_string();
        REQUIRE(out.has_value());
        REQUIRE(*out == text);
    }
}

TEST_CASE("patch: presets, last and only when there are some (X-43)", "[patch]")
{
    Patch p;
    p.presets.push_back(
        {"soft", {{{NodeId{3}}, Value::from(0.5)}, {{NodeId{4}, NodeId{1}}, Value::from(true)}}});
    // a text is a symbol in a file
    p.presets.push_back({"text", {{{NodeId{7}}, Value::symbol("hi")}}});
    const std::string s = save(p);
    REQUIRE(s.ends_with("\"value\": \"hi\"\n        }\n      ]\n    }\n  ]\n}\n"));
    REQUIRE(s.contains("\"node\": [4, 1]"));
    REQUIRE(load(s) == p);
    REQUIRE(save(load(s)) == s);
    REQUIRE(!save(Patch{}).contains("presets"));
    // a path must be there
    REQUIRE(!Patch::from_json_str(
        R"({"format":"hydridae.patch","version":2,"presets":[{"name":"a","values":[{"value":1}]}]})"));
    REQUIRE(!Patch::from_json_str(
        R"({"format":"hydridae.patch","version":2,"presets":[{"name":"a","extra":1}]})"));
}
