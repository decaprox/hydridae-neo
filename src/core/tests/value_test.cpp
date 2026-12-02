#include <cmath>
#include <limits>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/core/value.hpp"

using namespace hy;

namespace {
Value S(std::string_view s)
{
    return Value::symbol(s);
}
Value Str(std::string_view s)
{
    return Value::string(s);
}
Value F(double d)
{
    return Value::from(d);
}
Value I(std::int64_t i)
{
    return Value::from(i);
}
} // namespace

TEST_CASE("Value: size, defaults and cheap copies", "[value]")
{
    REQUIRE(sizeof(Value) <= 24);
    REQUIRE(Value().index() == 0);
    const Value big = Value::bytes(std::vector<std::uint8_t>(1 << 20));
    const Value copy = big; // O(1): shares the buffer
    REQUIRE(*copy.get_if<BytesPtr>() == *big.get_if<BytesPtr>());
}

TEST_CASE("Value: variant order is the protocol number", "[value]")
{
    const Waveform w{{}, 1.0, std::nullopt, Array::f64({})};
    const Value vs[] = {Value::bang(),
                        Value::from(true),
                        I(1),
                        F(1),
                        Value::quantity(1, Symbol::intern("V")),
                        S("a"),
                        Str("a"),
                        Value::list({}),
                        Value::dict({}),
                        Value::array(Array::f64({})),
                        Value::waveform(w),
                        Value::digital(Digital{}),
                        Value::image(Image{}),
                        Value::bytes({}),
                        Value::timestamp({}),
                        Value::error("e")};
    const char *names[] = {"bang",   "bool",  "int",       "float", "quantity", "symbol",
                           "string", "list",  "dict",      "array", "waveform", "digital",
                           "image",  "bytes", "timestamp", "error"};
    for (std::size_t i = 0; i < 16; ++i) {
        INFO(i);
        REQUIRE(vs[i].index() == i);
        REQUIRE(vs[i].type_name() == names[i]);
    }
}

TEST_CASE("Value: as_f64 / as_i64 / to_i64_lossy", "[value]")
{
    const Value q = Value::quantity(2.5, Symbol::intern("V"));
    REQUIRE(F(1.5).as_f64() == 1.5);
    REQUIRE(I(3).as_f64() == 3.0);
    REQUIRE(Value::from(true).as_f64() == 1.0);
    REQUIRE(q.as_f64() == 2.5);
    REQUIRE_FALSE(S("1").as_f64().has_value());
    REQUIRE_FALSE(Value::bang().as_f64().has_value());

    REQUIRE(I(3).as_i64() == 3);
    REQUIRE(Value::from(false).as_i64() == 0);
    REQUIRE_FALSE(F(3.0).as_i64().has_value()); // Float is not converted
    REQUIRE_FALSE(q.as_i64().has_value());

    const double inf = std::numeric_limits<double>::infinity();
    REQUIRE(F(2.9).to_i64_lossy() == 2);
    REQUIRE(F(-2.9).to_i64_lossy() == -2);
    REQUIRE(q.to_i64_lossy() == 2);
    REQUIRE(F(std::nan("")).to_i64_lossy() == 0);
    REQUIRE(F(inf).to_i64_lossy() == std::numeric_limits<std::int64_t>::max());
    REQUIRE(F(-inf).to_i64_lossy() == std::numeric_limits<std::int64_t>::min());
    REQUIRE(F(1e30).to_i64_lossy() == std::numeric_limits<std::int64_t>::max());
    REQUIRE(F(-1e30).to_i64_lossy() == std::numeric_limits<std::int64_t>::min());
    REQUIRE(I(7).to_i64_lossy() == 7);
    REQUIRE(Value::from(true).to_i64_lossy() == 1);
    REQUIRE(S("x").to_i64_lossy() == 0);
}

TEST_CASE("Value: is_number / is_truthy", "[value]")
{
    REQUIRE(I(1).is_number());
    REQUIRE(F(1).is_number());
    REQUIRE(Value::from(true).is_number());
    REQUIRE(Value::quantity(1, Symbol::intern("V")).is_number());
    REQUIRE_FALSE(S("1").is_number());

    REQUIRE(Value::bang().is_truthy());
    REQUIRE(Value::from(true).is_truthy());
    REQUIRE_FALSE(Value::from(false).is_truthy());
    REQUIRE_FALSE(I(0).is_truthy());
    REQUIRE(I(-1).is_truthy());
    REQUIRE_FALSE(F(0.0).is_truthy());
    REQUIRE(F(std::nan("")).is_truthy()); // NaN != 0
    REQUIRE_FALSE(Value::quantity(0, Symbol::intern("V")).is_truthy());
    REQUIRE(S("a").is_truthy());
    REQUIRE_FALSE(S("").is_truthy());
    REQUIRE(Str("a").is_truthy());
    REQUIRE_FALSE(Str("").is_truthy());
    REQUIRE(Value::list({I(0)}).is_truthy());
    REQUIRE_FALSE(Value::list({}).is_truthy());
    REQUIRE_FALSE(Value::dict({}).is_truthy()); // not numeric
    REQUIRE_FALSE(Value::bytes({1}).is_truthy());
}

TEST_CASE("Value: structural equality", "[value]")
{
    REQUIRE(I(1) != F(1.0));
    REQUIRE(S("a") != Str("a"));
    REQUIRE(Str("a") == Str("a"));
    REQUIRE(F(std::nan("")) != F(std::nan("")));
    REQUIRE(Value::list({I(1), Str("x")}) == Value::list({I(1), Str("x")}));
    REQUIRE(Value::list({I(1)}) != Value::list({I(2)}));
    REQUIRE(Value::dict({{Symbol::intern("k"), I(1)}}) ==
            Value::dict({{Symbol::intern("k"), I(1)}}));
    REQUIRE(Value::array(Array::f64({1, 2})) == Value::array(Array::f64({1, 2})));
    REQUIRE(Value::array(Array::u8({1})) != Value::array(Array::boolean({1})));
    REQUIRE(Value::bytes({1, 2}) == Value::bytes({1, 2}));
    REQUIRE(Value::bytes({1, 2}) != Value::bytes({1, 3}));
    REQUIRE(Value::error("e") == Value::error("e"));
    REQUIRE(Value::error("e") != Value::error("e", Symbol::intern("src")));
    const Waveform w{{5}, 0.5, Symbol::intern("V"), Array::f32({1.f})};
    REQUIRE(Value::waveform(w) == Value::waveform(w));
    Waveform w2 = w;
    w2.dt = 0.25;
    REQUIRE(Value::waveform(w) != Value::waveform(w2));
}

TEST_CASE("Value: loose_eq", "[value]")
{
    REQUIRE(loose_eq(I(1), F(1.0)));
    REQUIRE(loose_eq(Value::from(true), I(1)));
    REQUIRE(loose_eq(Value::quantity(2, Symbol::intern("V")), F(2.0)));
    REQUIRE_FALSE(loose_eq(I(1), F(1.5)));
    REQUIRE_FALSE(loose_eq(F(std::nan("")), F(std::nan(""))));
    REQUIRE(loose_eq(S("a"), Str("a")));
    REQUIRE(loose_eq(Str("a"), S("a")));
    REQUIRE_FALSE(loose_eq(S("a"), Str("b")));
    REQUIRE_FALSE(loose_eq(S("1"), I(1)));
    REQUIRE(loose_eq(Value::bang(), Value::bang()));
    REQUIRE_FALSE(loose_eq(Value::bang(), I(0)));
    REQUIRE(loose_eq(Value::list({I(1)}), Value::list({I(1)})));
    REQUIRE_FALSE(loose_eq(Value::list({I(1)}), Value::list({F(1.0)}))); // no deep loose compare
}

TEST_CASE("Value: rest_of", "[value]")
{
    REQUIRE(Value::rest_of({}) == Value::bang());
    const Value one[] = {I(5)};
    REQUIRE(Value::rest_of(one) == I(5));
    const Value two[] = {I(1), S("a")};
    REQUIRE(Value::rest_of(two) == Value::list({I(1), S("a")}));
}

TEST_CASE("Value: Dict keeps keys in Symbol order", "[value]")
{
    const Value d = Value::dict({{Symbol::intern("b"), I(2)}, {Symbol::intern("a"), I(1)}});
    REQUIRE(to_string(d) == "{a: 1, b: 2}");
}

TEST_CASE("to_string: scalars", "[value][to_string]")
{
    REQUIRE(to_string(Value::bang()) == "bang");
    REQUIRE(to_string(Value::from(true)) == "true");
    REQUIRE(to_string(Value::from(false)) == "false");
    REQUIRE(to_string(I(-42)) == "-42");
    REQUIRE(to_string(I(std::numeric_limits<std::int64_t>::min())) == "-9223372036854775808");
    REQUIRE(to_string(F(1)) == "1.0");
    REQUIRE(to_string(F(0.1)) == "0.1");
    REQUIRE(to_string(F(1e16)) == "1e16");
    REQUIRE(to_string(F(1e-7)) == "1e-7");
    REQUIRE(to_string(F(std::nan(""))) == "NaN");
    REQUIRE(to_string(Value::quantity(3.3, Symbol::intern("V"))) == "3.3 V");
    REQUIRE(to_string(Value::quantity(5, Symbol::intern("mA"))) == "5.0 mA");
    REQUIRE(to_string(S("hello world")) == "hello world");
    REQUIRE(to_string(Value::timestamp({1234})) == "<time 1234>");
    REQUIRE(to_string(Value::error("boom")) == "<error: boom>");
    REQUIRE(to_string(Value::bytes({1, 2, 3})) == "<bytes 3>");
}

TEST_CASE("to_string: String uses Rust {:?} escaping", "[value][to_string]")
{
    REQUIRE(to_string(Str("abc")) == "\"abc\"");
    REQUIRE(to_string(Str("a\"b\\c")) == "\"a\\\"b\\\\c\"");
    REQUIRE(to_string(Str("l1\nl2\r\t")) == "\"l1\\nl2\\r\\t\"");
    REQUIRE(to_string(Str(std::string("a\0b", 3))) == "\"a\\0b\"");
    REQUIRE(to_string(Str("\x01\x1b\x7f")) == "\"\\u{1}\\u{1b}\\u{7f}\"");
    REQUIRE(to_string(Str("it's")) == "\"it's\""); // single quote is not escaped in str
    REQUIRE(to_string(Str("\xC3\xA9 \xCE\xA9")) ==
            "\"\xC3\xA9 \xCE\xA9\"");                     // printable non-ASCII as is
    REQUIRE(to_string(Str("\xC2\x85")) == "\"\\u{85}\""); // C1 control
    REQUIRE(to_string(Str("")) == "\"\"");
}

TEST_CASE("to_string: List and Dict", "[value][to_string]")
{
    REQUIRE(to_string(Value::list({})) == "");
    REQUIRE(to_string(Value::list({I(1), F(2), S("a")})) == "1 2.0 a");
    REQUIRE(to_string(Value::list({I(1), Value::list({I(2), I(3)}), I(4)})) == "1 [2 3] 4");
    REQUIRE(to_string(Value::list({Value::list({})})) == "[]");
    REQUIRE(to_string(Value::list({Value::list({Value::list({I(1)})})})) == "[[1]]");
    REQUIRE(to_string(Value::dict({})) == "{}");
    // Dict values are printed with plain Display: a list is not bracketed.
    REQUIRE(to_string(Value::dict({{Symbol::intern("k"), Value::list({I(1), I(2)})},
                                   {Symbol::intern("j"), Str("s")}})) == "{j: \"s\", k: 1 2}");
}

TEST_CASE("to_string: arrays", "[value][to_string]")
{
    REQUIRE(to_string(Value::array(Array::f64({}))) == "[]");
    REQUIRE(to_string(Value::array(Array::f64({1, 0.5, 1e20}))) == "[1.0 0.5 1e20]");
    REQUIRE(to_string(Value::array(Array::f32({0.1f}))) == "[0.10000000149011612]");
    REQUIRE(to_string(Value::array(Array::i64({-1, 2}))) == "[-1 2]");
    REQUIRE(to_string(Value::array(Array::u8({0, 255}))) == "[0 255]");
    REQUIRE(to_string(Value::array(Array::boolean({1, 0}))) == "[true false]");
    REQUIRE(to_string(Value::array(Array::i64(std::vector<std::int64_t>(16, 7)))).size() ==
            1 + 16 * 2 - 1 + 1);
    REQUIRE(to_string(Value::array(Array::i64(std::vector<std::int64_t>(17, 7)))) == "<array 17>");
}

TEST_CASE("to_string: heavy types", "[value][to_string]")
{
    const Value w =
        Value::waveform(Waveform{{}, 0.001, Symbol::intern("V"), Array::f64({1, 2, 3})});
    REQUIRE(to_string(w) == "<waveform 3 @ dt=0.001s>");
    REQUIRE(to_string(Value::waveform(Waveform{{}, 1e-7, std::nullopt, Array::f64({})})) ==
            "<waveform 0 @ dt=0.0000001s>"); // display form never has an exponent

    Digital d;
    d.channels = {Symbol::intern("D0"), Symbol::intern("D1")};
    d.unit_size = 2;
    d.data = std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>(10, 0));
    REQUIRE(d.sample_count() == 5);
    REQUIRE(to_string(Value::digital(d)) == "<digital 2 ch \xC3\x97 5 samples>");

    Image im;
    im.width = 640;
    im.height = 480;
    im.format = PixelFormat::Rgba8;
    REQUIRE(to_string(Value::image(im)) == "<image 640x480 Rgba8>");
}

TEST_CASE("Digital: channel bits", "[value]")
{
    Digital d;
    d.unit_size = 2;
    d.data = std::make_shared<const std::vector<std::uint8_t>>(
        std::vector<std::uint8_t>{0b0000'0101, 0b1000'0000, 0b0000'0010, 0});
    REQUIRE(d.bit(0, 0));
    REQUIRE_FALSE(d.bit(0, 1));
    REQUIRE(d.bit(0, 2));
    REQUIRE(d.bit(0, 15));
    REQUIRE(d.bit(1, 1));
    REQUIRE_FALSE(d.bit(2, 0)); // out of range
    REQUIRE_FALSE(d.bit(0, 16));
}

TEST_CASE("Array: accessors", "[value]")
{
    const Array a = Array::boolean({1, 0, 1});
    REQUIRE(a.kind() == Array::Kind::Bool);
    REQUIRE(a.size() == 3);
    REQUIRE(a.get_f64(0) == 1.0);
    REQUIRE_FALSE(a.get_f64(3).has_value());
    REQUIRE(Array::u8({}).kind() == Array::Kind::U8);
    REQUIRE(sizeof(Array) == 16);
}

// Value copies and moves scalars without the variant's visit and never destroys them (the hot
// path of a cascade); everything else must still be counted and released exactly once.
TEST_CASE("value: copy and move across scalar and shared alternatives")
{
    const std::vector<Value> samples{Value(),
                                     Value::from(true),
                                     Value::from(std::int64_t{-7}),
                                     Value::from(2.5),
                                     Value::quantity(3.0, Symbol::intern("V")),
                                     Value::symbol("sym"),
                                     Value::timestamp(Timestamp{42}),
                                     Value::string("text"),
                                     Value::list({Value::from(1), Value::from(2)}),
                                     Value::array(Array::f64({1.0, 2.0}))};
    for (const Value &a : samples) {
        for (const Value &b : samples) {
            Value x = a;
            REQUIRE(x == a);
            x = b; // copy-assign over every other alternative
            REQUIRE(x == b);
            Value y = b;
            Value z = a;
            z = std::move(y); // move-assign over every other alternative
            REQUIRE(z == b);
            Value w(std::move(z));
            REQUIRE(w == b);
            const Value &same = w;
            w = same; // self-assignment keeps the value
            REQUIRE(w == b);
        }
    }
}

TEST_CASE("value: shared payloads are released once")
{
    auto list = std::make_shared<const std::vector<Value>>(std::vector<Value>{Value::from(1)});
    const std::weak_ptr<const std::vector<Value>> watch = list;
    {
        Value a(Value::Variant(std::in_place_index<7>, std::move(list)));
        Value b = a;
        Value c = std::move(a);
        b = Value::from(1.0); // a scalar replaces the list: one reference less
        c = b;                // and again
        REQUIRE(watch.expired());
        a = Value::from(2.0); // a moved-from list can take a new value
        REQUIRE(a == Value::from(2.0));
    }
    REQUIRE(watch.expired());
}
