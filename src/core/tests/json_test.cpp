#include <cmath>
#include <limits>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/core/json.hpp"
#include "hy/core/number_format.hpp"

using namespace hy;

namespace {
Value parse(std::string_view s)
{
    auto v = value_from_json_text(s);
    REQUIRE(v.has_value());
    return *v;
}
std::string write(const Value &v, JsonStyle st = {})
{
    auto s = value_to_json_text(v, st);
    REQUIRE(s.has_value());
    return *s;
}
Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}
} // namespace

TEST_CASE("json: reading maps literals to Value types", "[json]")
{
    REQUIRE(parse("null") == Value::bang());
    REQUIRE(parse("true") == Value::from(true));
    REQUIRE(parse("false") == Value::from(false));
    REQUIRE(parse("1") == I(1));
    REQUIRE(parse("-7") == I(-7));
    REQUIRE(parse("1.0") == F(1.0));
    REQUIRE(parse("2.0") == F(2.0));
    REQUIRE(parse("1e0") == F(1.0));
    REQUIRE(parse("1E2") == F(100.0));
    REQUIRE(parse("0.5") == F(0.5));
    REQUIRE(parse("\"a\"") == Value::symbol("a"));
    REQUIRE(parse("[]") == Value::list({}));
    REQUIRE(parse("{}") == Value::dict({}));
}

TEST_CASE("json: Int and Float stay different", "[json]")
{
    REQUIRE_FALSE(parse("1") == parse("1.0"));
    REQUIRE(parse("1").get_if<std::int64_t>() != nullptr);
    REQUIRE(parse("1.0").get_if<double>() != nullptr);
    REQUIRE(write(parse("[1, 1.0, 1e0]")) == "[1,1.0,1.0]");
}

TEST_CASE("json: int64 boundaries", "[json]")
{
    REQUIRE(parse("9223372036854775807") == I(std::numeric_limits<std::int64_t>::max()));
    REQUIRE(parse("-9223372036854775808") == I(std::numeric_limits<std::int64_t>::min()));
    // Beyond int64 (also uint64): Float
    REQUIRE(parse("9223372036854775808") == F(9223372036854775808.0));
    REQUIRE(parse("18446744073709551615") == F(18446744073709551615.0));
    REQUIRE(parse("100000000000000000000000") == F(1e23));
    REQUIRE(parse("-9223372036854775809") == F(-9223372036854775809.0));
}

TEST_CASE("json: strings become Symbols, objects become Dicts", "[json]")
{
    const Value v = parse(R"({"b": [1, "x"], "a": null})");
    const auto &d = **v.get_if<DictPtr>();
    REQUIRE(d.size() == 2);
    REQUIRE(d.begin()->first == Symbol::intern("a")); // Symbol order, not document order
    REQUIRE(d.at(Symbol::intern("b")) == Value::list({I(1), Value::symbol("x")}));
    // A String does not survive the round trip as a String
    const Value back = parse(write(Value::string("hi")));
    REQUIRE(back == Value::symbol("hi"));
    REQUIRE_FALSE(back == Value::string("hi"));
}

TEST_CASE("json: reading rejects bad input", "[json]")
{
    for (const char *bad : {"", "{", "[1,]", "NaN", "Infinity", "-Infinity", "1e999", "-1e999",
                            "'a'", "{\"a\":1,}", "01", "1 2", "\"\xff\""}) {
        INFO(bad);
        REQUIRE_FALSE(value_from_json_text(bad).has_value());
    }
    std::string deep(200, '[');
    deep += std::string(200, ']');
    REQUIRE_FALSE(value_from_json_text(deep).has_value());
    std::string ok(100, '[');
    ok += std::string(100, ']');
    REQUIRE(value_from_json_text(ok).has_value());
}

TEST_CASE("json: whitespace is free; duplicate keys: the last wins", "[json]")
{
    REQUIRE(parse(" \n\t[ 1 ,\r\n 2 ] ") == Value::list({I(1), I(2)}));
    const Value v = parse(R"({"a":1,"a":2})");
    REQUIRE((**v.get_if<DictPtr>()).at(Symbol::intern("a")) == I(2));
}

TEST_CASE("json: writing light values (compact)", "[json]")
{
    REQUIRE(write(Value::bang()) == "null");
    REQUIRE(write(Value::from(true)) == "true");
    REQUIRE(write(I(-3)) == "-3");
    REQUIRE(write(F(2.0)) == "2.0");
    REQUIRE(write(F(0.1)) == "0.1");
    REQUIRE(write(F(1e16)) == "1e+16");
    REQUIRE(write(F(1.5e-6)) == "1.5e-6");
    REQUIRE(write(F(-0.0)) == "-0.0");
    REQUIRE(write(Value::symbol("a")) == "\"a\"");
    REQUIRE(write(Value::string("a")) == "\"a\"");
    REQUIRE(write(Value::list({})) == "[]");
    REQUIRE(write(Value::dict({})) == "{}");
    REQUIRE(write(Value::dict({{Symbol::intern("z"), I(1)}, {Symbol::intern("a"), F(2)}})) ==
            R"({"a":2.0,"z":1})");
}

TEST_CASE("json: string escaping", "[json]")
{
    REQUIRE(write(Value::string("a\"b\\c")) == R"("a\"b\\c")");
    REQUIRE(write(Value::string("\b\f\n\r\t")) == R"("\b\f\n\r\t")");
    REQUIRE(write(Value::string(std::string("\x01\x1f", 2))) == R"("\u0001\u001f")");
    REQUIRE(write(Value::string(std::string("\0", 1))) == R"("\u0000")");
    // Not escaped: '/', DEL, non-ASCII
    REQUIRE(write(Value::string("/\x7f")) == "\"/\x7f\"");
    REQUIRE(write(Value::string("\xd0\xbf\xd1\x80")) == "\"\xd0\xbf\xd1\x80\"");
    // Round trip through the parser
    const std::string s = "q\"\\\n\x01 \xd0\xbf";
    REQUIRE(parse(write(Value::string(s))) == Value::symbol(s));
}

TEST_CASE("json: pretty layout is serde_json to_string_pretty", "[json]")
{
    const Value v = parse(R"({"b":[1,2.5,[]],"a":{},"c":{"x":null}})");
    const std::string expect = "{\n"
                               "  \"a\": {},\n"
                               "  \"b\": [\n"
                               "    1,\n"
                               "    2.5,\n"
                               "    []\n"
                               "  ],\n"
                               "  \"c\": {\n"
                               "    \"x\": null\n"
                               "  }\n"
                               "}";
    REQUIRE(write(v, {.pretty = true}) == expect);
    REQUIRE(write(Value::list({}), {.pretty = true}) == "[]");
    REQUIRE(write(I(1), {.pretty = true}) == "1");
    // Starting depth: used when the patch writer embeds attrs
    REQUIRE(write(Value::list({I(1)}), {.pretty = true, .depth = 2}) == "[\n      1\n    ]");
    // Pretty output reads back to the same value
    REQUIRE(parse(expect) == v);
}

TEST_CASE("json: writing refuses what a patch cannot hold", "[json]")
{
    const auto nan = value_to_json_text(F(std::nan("")));
    REQUIRE_FALSE(nan.has_value());
    REQUIRE(nan.error().message == "value of type `non-finite float` cannot be stored in a patch");
    REQUIRE_FALSE(value_to_json_text(F(std::numeric_limits<double>::infinity())).has_value());
    REQUIRE_FALSE(value_to_json_text(F(-std::numeric_limits<double>::infinity())).has_value());

    const auto q = value_to_json_text(Value::quantity(1.0, Symbol::intern("V")));
    REQUIRE(q.error().message == "value of type `quantity` cannot be stored in a patch");
    REQUIRE(value_to_json_text(Value::bytes({1, 2})).error().message ==
            "value of type `bytes` cannot be stored in a patch");
    REQUIRE(value_to_json_text(Value::array(Array::f64({1.0}))).error().message ==
            "value of type `array` cannot be stored in a patch");
    REQUIRE(value_to_json_text(Value::timestamp(Timestamp{})).error().message ==
            "value of type `timestamp` cannot be stored in a patch");
    REQUIRE(value_to_json_text(Value::error("x")).error().message ==
            "value of type `error` cannot be stored in a patch");

    // A failure deep inside leaves `out` as it was
    std::string out = "keep";
    const Value bad = Value::list({I(1), Value::dict({{Symbol::intern("k"), F(std::nan(""))}})});
    REQUIRE_FALSE(write_json(bad, out).has_value());
    REQUIRE(out == "keep");
}

TEST_CASE("json: round trip of light values", "[json]")
{
    const Value v = Value::dict({{Symbol::intern("n"), Value::list({I(1), F(1.0), F(-2.5e-7)})},
                                 {Symbol::intern("s"), Value::symbol("text")},
                                 {Symbol::intern("b"), Value::from(false)},
                                 {Symbol::intern("z"), Value::bang()}});
    REQUIRE(parse(write(v)) == v);
    REQUIRE(parse(write(v, {.pretty = true})) == v);
    // Numbers keep their syntax on the second pass
    const std::string s = write(parse("[1, 1.0, 1e16, 1.5e-6, 0.00001, 9900000000000000.0]"));
    REQUIRE(s == "[1,1.0,1e+16,1.5e-6,0.00001,9900000000000000.0]");
}

TEST_CASE("json: f32 writing (patch pos and panel)", "[json][f32]")
{
    const auto f = [](float x) { return fmt_json(x); };
    REQUIRE(f(16777217.0f) == "16777216.0");
    REQUIRE(f(0.1f) == "0.1");
    REQUIRE(f(1e-5f) == "0.00001");
    REQUIRE(f(3.4e38f) == "3.4e+38");
    REQUIRE(f(40.0f) == "40.0");
    REQUIRE(f(1e13f) == "1e+13");
    REQUIRE(f(1e-7f) == "1e-7");
    REQUIRE_FALSE(f(std::nanf("")).has_value());
    REQUIRE_FALSE(f(std::numeric_limits<float>::infinity()).has_value());
    REQUIRE_FALSE(f(-std::numeric_limits<float>::infinity()).has_value());
}
