// MQTT payloads (port of the test of rust:crates/hy-io-mqtt/src/lib.rs, plus bytes, quantities
// and topic filters).
#include "catch_amalgamated.hpp"
#include "hy/io_mqtt/payload.hpp"

using namespace hy;
using namespace hy::io_mqtt;

namespace {

std::vector<std::uint8_t> b(std::string_view s)
{
    return std::vector<std::uint8_t>(s.begin(), s.end());
}

} // namespace

TEST_CASE("payloads", "[mqtt]")
{
    REQUIRE(decode(b("21.5")) == Value::from(21.5));
    REQUIRE(decode(b("5")) == Value::from(5));
    REQUIRE(decode(b("on")) == Value::string("on"));
    REQUIRE(decode(b("\"on\"")) == Value::symbol("on")); // JSON strings become symbols
    const Value d = decode(b(R"({"temp": 21, "ok": true})"));
    REQUIRE(d == Value::dict({{Symbol::intern("ok"), Value::from(true)},
                              {Symbol::intern("temp"), Value::from(21)}}));
    REQUIRE(decode(std::vector<std::uint8_t>{0xFF, 0xFE, 0x00}) ==
            Value::bytes({0xFF, 0xFE, 0x00}));
    REQUIRE(decode(b("")) == Value::string(""));

    REQUIRE(*encode(Value::symbol("on")) == b("on"));
    REQUIRE(*encode(Value::string("ün")) == b("ün"));
    REQUIRE(*encode(Value::from(1.5)) == b("1.5"));
    REQUIRE(*encode(Value::from(3)) == b("3"));
    REQUIRE(*encode(Value::from(true)) == b("true"));
    REQUIRE(*encode(Value::list({Value::from(1), Value::from(2)})) == b("[1,2]"));
    REQUIRE(*encode(Value::bang()) == b(""));
    REQUIRE(*encode(Value::quantity(2.0, Symbol::intern("V"))) == b("2"));
    REQUIRE(*encode(Value::quantity(0.25, Symbol::intern("A"))) == b("0.25"));
    REQUIRE(*encode(Value::bytes({1, 2})) == std::vector<std::uint8_t>{1, 2});
    REQUIRE(!encode(Value::array(Array::f64({1.0}))).has_value());
}

TEST_CASE("topic filters", "[mqtt]")
{
    REQUIRE(topic_matches("a/b", "a/b"));
    REQUIRE(!topic_matches("a/b", "a/c"));
    REQUIRE(topic_matches("a/+/c", "a/x/c"));
    REQUIRE(!topic_matches("a/+", "a/x/c"));
    REQUIRE(topic_matches("a/#", "a/x/c"));
    REQUIRE(topic_matches("#", "anything/at/all"));
    REQUIRE(!topic_matches("a/b/c", "a/b"));
}
