#include <string>

#include "catch_amalgamated.hpp"
#include "hy/core/text.hpp"

using namespace hy;

namespace {
Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}
BoxText parse(std::string_view s)
{
    auto b = parse_box(s);
    REQUIRE(b.has_value());
    return *b;
}
} // namespace

TEST_CASE("text: type, arguments and attributes", "[text]")
{
    const BoxText b = parse("metro 100 @autostart @label \"my metro\" @range 0 10");
    REQUIRE(b.ty == "metro");
    REQUIRE(b.args == std::vector<Value>{I(100)});
    REQUIRE(b.attrs.at("autostart") == Value::from(true));
    REQUIRE(b.attrs.at("label") == Value::string("my metro"));
    REQUIRE(b.attrs.at("range") == Value::list({I(0), I(10)}));
    REQUIRE(b.attrs.size() == 3);
}

TEST_CASE("text: atoms", "[text]")
{
    REQUIRE(parse_atom("1.") == F(1.0));
    REQUIRE(parse_atom(".5") == F(0.5));
    REQUIRE(parse_atom("-2") == I(-2));
    REQUIRE(parse_atom("+2") == I(2));
    REQUIRE(parse_atom("+2.5") == F(2.5));
    REQUIRE(parse_atom("1e3") == F(1000.0));
    REQUIRE(parse_atom("1e+3") == F(1000.0));
    REQUIRE(parse_atom("-1.5e-3") == F(-0.0015));
    REQUIRE(parse_atom("0") == I(0));
    REQUIRE(parse_atom("007") == I(7));
    REQUIRE(parse_atom("true") == Value::from(true));
    REQUIRE(parse_atom("false") == Value::from(false));
    REQUIRE(parse_atom("True") == Value::symbol("True"));
    // int64 overflow falls through to Float
    REQUIRE(parse_atom("9223372036854775807") == I(INT64_MAX));
    REQUIRE(parse_atom("9223372036854775808") == F(9223372036854775808.0));
    // Symbols
    for (const char *s :
         {"+",  "-",     ".",     "inf",  "nan", "+inf", "-inf", "-nan",  "infinity", "e3",
          "1e", "1_000", "1.2.3", "0x10", "++1", "+-1",  "-+1",  "1e999", "--1",      "abc"}) {
        INFO(s);
        REQUIRE(parse_atom(s) == Value::symbol(s));
    }
    REQUIRE(parse_atom("1e-999") == F(0.0));
    REQUIRE(parse_atom("") == Value::symbol(""));
}

TEST_CASE("text: operators are node types", "[text]")
{
    const BoxText b = parse("+ 5");
    REQUIRE(b.ty == "+");
    REQUIRE(b.args == std::vector<Value>{I(5)});
}

TEST_CASE("text: strings", "[text]")
{
    const BoxText b = parse(R"(print "a b" "q\"x" "n\nt\tz" "\\" "\q" "")");
    REQUIRE(b.args == std::vector<Value>{Value::string("a b"), Value::string("q\"x"),
                                         Value::string("n\nt\tz"), Value::string("\\"),
                                         Value::string("q"), Value::string("")});
    // A quote inside a word is not a string start
    REQUIRE(parse("a b\"c").args == std::vector<Value>{Value::symbol("b\"c")});
    // A string as the first atom is the type, in its Display form
    REQUIRE(parse("\"a b\" 1").ty == "\"a b\"");
}

TEST_CASE("text: attribute rules", "[text]")
{
    // The last repeat wins
    REQUIRE(parse("x @a 1 @a 2").attrs.at("a") == I(2));
    // No arguments after an attribute go back to args
    const BoxText b = parse("x 1 @a 2 3 4 @b");
    REQUIRE(b.args == std::vector<Value>{I(1)});
    REQUIRE(b.attrs.at("a") == Value::list({I(2), I(3), I(4)}));
    REQUIRE(b.attrs.at("b") == Value::from(true));
    // Attribute values are atoms
    REQUIRE(parse("x @a true").attrs.at("a") == Value::from(true));
    REQUIRE(parse("x @a 0.5").attrs.at("a") == F(0.5));
}

TEST_CASE("text: Unicode whitespace separates words", "[text]")
{
    REQUIRE(parse("a\t1\n2\r3").args.size() == 3);
    REQUIRE(parse("a\xc2\xa0"
                  "1")
                .args == std::vector<Value>{I(1)}); // U+00A0
    REQUIRE(parse("a\xe3\x80\x80"
                  "1")
                .args == std::vector<Value>{I(1)}); // U+3000
    REQUIRE(parse("a\xe2\x80\x83"
                  "1")
                .args == std::vector<Value>{I(1)}); // U+2003
    REQUIRE(parse("\xe2\x80\xa8 a").ty == "a");     // U+2028
    // Non-space non-ASCII stays inside the word
    REQUIRE(parse("a \xd0\xbf\xd1\x80").args ==
            std::vector<Value>{Value::symbol("\xd0\xbf\xd1\x80")});
}

TEST_CASE("text: errors", "[text]")
{
    for (const char *s : {"", "  ", "\n\t", "@a 1", "  @a"}) {
        INFO(s);
        const auto r = parse_box(s);
        REQUIRE_FALSE(r.has_value());
        REQUIRE(r.error().kind == TextError::Kind::Empty);
    }
    REQUIRE(parse_box("p \"abc").error().kind == TextError::Kind::UnterminatedString);
    REQUIRE(parse_box("p \"abc\\").error().kind == TextError::Kind::UnterminatedString);
    REQUIRE(parse_box("\"").error().kind == TextError::Kind::UnterminatedString);
    REQUIRE(parse_box("p @").error().kind == TextError::Kind::EmptyAttr);
    REQUIRE(parse_box("p @ a").error().kind == TextError::Kind::EmptyAttr);
    REQUIRE(parse_box("").error().message() == "empty node text");
    REQUIRE(parse_box("\"").error().message() == "unterminated string");
    REQUIRE(parse_box("p @").error().message() == "attribute name expected after `@`");
}

TEST_CASE("text: format_box", "[text]")
{
    const Attrs attrs{{"autostart", Value::from(true)},
                      {"label", Value::string("a \"b\"\n")},
                      {"range", Value::list({I(0), F(10)})},
                      {"off", Value::from(false)}};
    const std::vector<Value> args{I(100),
                                  F(0.5),
                                  Value::string("x y"),
                                  Value::symbol("a b"),
                                  Value::symbol(""),
                                  Value::symbol("plain"),
                                  Value::from(true),
                                  Value::list({I(1), Value::string("z")})};
    REQUIRE(format_box("metro", args, attrs) ==
            "metro 100 0.5 \"x y\" \"a b\" \"\" plain true 1 \"z\" @autostart @label "
            "\"a \\\"b\\\"\\n\" @off false @range 0 10.0");
    REQUIRE(format_box("bang", {}, {}) == "bang");
    REQUIRE(format_box("a", std::vector<Value>{F(1.0), F(1e20), Value::bang()}, {}) ==
            "a 1.0 1e20 bang");
}

TEST_CASE("text: format round trip", "[text]")
{
    const BoxText b = parse("route set \"a b\" 2 0.5 @policy any @verbose");
    REQUIRE(parse(format_box(b.ty, b.args, b.attrs)) == b);
    const BoxText c = parse("x \"tab\\there\" -3 1e3 @k \"q\\\"\\\\\" @l 1 \"two words\" 3.5");
    REQUIRE(parse(format_box(c.ty, c.args, c.attrs)) == c);
    // Whitespace is normalized
    REQUIRE(format_box(b.ty, b.args, b.attrs) == "route set \"a b\" 2 0.5 @policy any @verbose");
}

TEST_CASE("text: arg_symbol", "[text]")
{
    const std::vector<Value> args{Value::symbol("a"), I(1), Value::string("s")};
    REQUIRE(arg_symbol(args, 0) == Symbol::intern("a"));
    REQUIRE_FALSE(arg_symbol(args, 1).has_value());
    REQUIRE_FALSE(arg_symbol(args, 2).has_value());
    REQUIRE_FALSE(arg_symbol(args, 3).has_value());
}
