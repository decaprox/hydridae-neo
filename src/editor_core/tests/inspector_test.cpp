#include "catch_amalgamated.hpp"
#include "hy/editor_core/inspector_model.hpp"

using namespace hy;
using namespace hy::editor;
using protocol::NodeView;

TEST_CASE("a send field is parsed like the Rust inspector", "[inspector]")
{
    REQUIRE(parse_value("") == Value::bang());
    REQUIRE(parse_value("   ") == Value::bang());
    REQUIRE(parse_value("42") == Value::from(std::int64_t{42}));
    REQUIRE(parse_value("-3") == Value::from(std::int64_t{-3}));
    REQUIRE(parse_value("0.5") == Value::from(0.5));
    REQUIRE(parse_value("true") == Value::from(true));
    REQUIRE(parse_value("set") == Value::symbol("set"));
    REQUIRE(parse_value("\"hello world\"") == Value::string("hello world"));
    REQUIRE(parse_value("set 1 2.5") ==
            Value::list({Value::symbol("set"), Value::from(std::int64_t{1}), Value::from(2.5)}));
}

TEST_CASE("code: which nodes have it, how it is read and written", "[inspector]")
{
    REQUIRE(has_code("py"));
    REQUIRE(has_code("expr"));
    REQUIRE_FALSE(has_code("metro"));
    NodeView n;
    n.ty = "expr";
    n.args = {Value::symbol("x"), Value::symbol("*"), Value::from(std::int64_t{2})};
    REQUIRE(code_text(n) == "x * 2");
    n.attrs["code"] = code_value("a = 1\nb = a + 1");
    REQUIRE(code_text(n) == "a = 1\nb = a + 1");
    REQUIRE(code_value("one") == Value::list({Value::string("one")}));
    REQUIRE(code_value("a\n\nb") ==
            Value::list({Value::string("a"), Value::string(""), Value::string("b")}));
    n.attrs["code"] = Value::string("y = x");
    REQUIRE(code_text(n) == "y = x");
}

TEST_CASE("live values: the outlets of the only selected node", "[inspector]")
{
    protocol::Snapshot snap;
    NodeView n;
    n.id = NodeId{4};
    n.ports.outlets = {PortSpec{"a", PortType::Any, false, ""},
                       PortSpec{"b", PortType::Any, false, ""}};
    snap.nodes = {n};
    REQUIRE(watched_outlets(snap, {NodeId{4}}) ==
            std::vector<PortRef>{PortRef{NodeId{4}, 0}, PortRef{NodeId{4}, 1}});
    REQUIRE(watched_outlets(snap, {}).empty());
    REQUIRE(watched_outlets(snap, {NodeId{4}, NodeId{5}}).empty());
    REQUIRE(watched_outlets(snap, {NodeId{9}}).empty());
}

TEST_CASE("earlier and later stay inside the list", "[inspector]")
{
    REQUIRE(reorder_index(0, 3, false) == 0);
    REQUIRE(reorder_index(1, 3, false) == 0);
    REQUIRE(reorder_index(1, 3, true) == 2);
    REQUIRE(reorder_index(2, 3, true) == 2);
    REQUIRE(reorder_index(0, 0, true) == 0);
}

TEST_CASE("attribute rows: documented ones with defaults, then the set ones", "[inspector]")
{
    NodeDoc d("video", "ui", "Shows images. @label names it; mail a@b.c is not one.");
    d.args = "[@width 640] [@quality 70] [@autostart] [@space hsv|rgb] [@in var…]";
    const auto docs = doc_attrs(d);
    REQUIRE(docs == std::vector<std::pair<std::string, std::string>>{{"width", "640"},
                                                                     {"quality", "70"},
                                                                     {"autostart", ""},
                                                                     {"space", ""},
                                                                     {"in", ""},
                                                                     {"label", ""}});
    NodeView n;
    n.ty = "video";
    n.attrs = {{"quality", Value::from(std::int64_t{90})},
               {"size", Value::list({Value::from(320.0), Value::from(240.0)})},
               {"title", Value::string("cam one")},
               {"color", Value::symbol("red")}};
    const auto rows = attr_rows(n, &d);
    std::vector<std::string> names;
    for (const auto &r : rows)
        names.push_back(r.name);
    REQUIRE(names == std::vector<std::string>{"width", "quality", "autostart", "space", "in",
                                              "label", "color", "size", "title"});
    REQUIRE_FALSE(rows[0].set);
    REQUIRE(rows[0].hint == "640");
    REQUIRE(rows[1].set);
    REQUIRE(rows[1].text == "90");
    REQUIRE(rows[8].text == "\"cam one\"");
    REQUIRE(rows[6].text == "red");

    // a code node's code and a note's text and tone have their own fields
    NodeView py;
    py.ty = "py";
    py.attrs = {{"code", Value::string("x")}, {"async", Value::from(true)}};
    REQUIRE(attr_rows(py, nullptr).size() == 1);
    NodeView note;
    note.ty = "note";
    note.widget = "note";
    note.attrs = {{"text", Value::string("# hi")}, {"tone", Value::symbol("dim")}};
    REQUIRE(attr_rows(note, nullptr).empty());
}

TEST_CASE("an attribute's text round-trips; empty removes", "[inspector]")
{
    for (const Value &v :
         {Value::from(std::int64_t{3}), Value::from(0.25), Value::from(true), Value::symbol("hann"),
          Value::string("two words"), Value::list({Value::from(1.0), Value::from(2.0)})})
        REQUIRE(attr_value(attr_text(v)) == v);
    REQUIRE_FALSE(attr_value(""));
    REQUIRE_FALSE(attr_value("  "));
    REQUIRE(valid_attr_name("min"));
    REQUIRE(valid_attr_name("sigma_color"));
    REQUIRE_FALSE(valid_attr_name(""));
    REQUIRE_FALSE(valid_attr_name("1x"));
    REQUIRE_FALSE(valid_attr_name("a b"));
}
