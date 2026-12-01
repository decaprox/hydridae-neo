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
