// OSC codec: every type, nested bundles with time tags, garbage.
#include <cmath>

#include "catch_amalgamated.hpp"
#include "hy/io_osc/codec.hpp"

using namespace hy;
using namespace hy::io_osc;

namespace {

Value sym(std::string_view s)
{
    return Value::symbol(s);
}

Bytes raw(std::initializer_list<int> b)
{
    Bytes out;
    for (int x : b)
        out.push_back(static_cast<std::uint8_t>(x));
    return out;
}

} // namespace

TEST_CASE("round trip of what encode writes (rosc test)", "[osc]")
{
    const Value v = Value::list(
        {sym("/fader/1"), Value::from(0.5), Value::from(3), sym("on"), Value::from(true)});
    const auto bytes = encode(v);
    REQUIRE(bytes.has_value());
    REQUIRE(*decode(*bytes) == std::vector{v});
    REQUIRE(encode(Value::list({sym("nope")})).error() ==
            "OSC address must start with `/`, got `nope`");
}

TEST_CASE("the wire format of a message", "[osc]")
{
    const auto b = encode(Value::list({sym("/a"), Value::from(1), Value::string("hi")}));
    REQUIRE(*b == raw({'/', 'a', 0, 0, ',', 'i', 's', 0, 0, 0, 0, 1, 'h', 'i', 0, 0}));
    // a bare address
    REQUIRE(*encode(sym("/x")) == raw({'/', 'x', 0, 0, ',', 0, 0, 0}));
}

TEST_CASE("every type", "[osc]")
{
    const Value v = Value::list({
        sym("/all"),
        Value::from(std::int64_t{-5}),                                // i
        Value::from(std::int64_t{1} << 40),                           // h
        Value::from(0.25),                                            // f
        Value::quantity(1.5, Symbol::intern("V")),                    // f
        Value::from(true),                                            // T
        Value::from(false),                                           // F
        Value::string("text"),                                        // s (comes back a symbol)
        Value::bytes({1, 2, 3, 4, 5}),                                // b
        Value::bang(),                                                // N
        Value::list({Value::from(1), Value::list({Value::from(2)})}), // [ i [ i ] ]
    });
    const auto bytes = encode(v);
    REQUIRE(bytes.has_value());
    const Value back = decode(*bytes)->at(0);
    REQUIRE(back == Value::list({sym("/all"), Value::from(std::int64_t{-5}),
                                 Value::from(std::int64_t{1} << 40), Value::from(0.25),
                                 Value::from(1.5), Value::from(true), Value::from(false),
                                 sym("text"), Value::bytes({1, 2, 3, 4, 5}), Value::bang(),
                                 Value::list({Value::from(1), Value::list({Value::from(2)})})}));
    REQUIRE(encode(Value::list({sym("/x"), Value::array(Array::f64({1.0}))})).error() ==
            "cannot send array over OSC");
}

TEST_CASE("types encode does not write: d c I t m r S", "[osc]")
{
    Bytes m = raw({'/', 't', 0, 0, ',', 'd', 'c', 'I', 't', 'm', 'r', 'S', 0, 0, 0, 0});
    const auto put = [&m](std::initializer_list<int> b) {
        for (int x : b)
            m.push_back(static_cast<std::uint8_t>(x));
    };
    put({0x3F, 0xF8, 0, 0, 0, 0, 0, 0}); // d 1.5
    put({0, 0, 0, 'A'});                 // c
    put({0, 0, 0, 1, 0, 0, 0, 2});       // t
    put({1, 2, 3, 4});                   // m
    put({5, 6, 7, 8});                   // r
    put({'s', 'y', 0, 0});               // S
    const Value v = decode(m)->at(0);
    REQUIRE(v == Value::list(
                     {sym("/t"), Value::from(1.5), sym("A"),
                      Value::from(std::numeric_limits<double>::infinity()),
                      Value::from((std::int64_t{1} << 32) | 2),
                      Value::list({Value::from(1), Value::from(2), Value::from(3), Value::from(4)}),
                      Value::list({Value::from(5), Value::from(6), Value::from(7), Value::from(8)}),
                      sym("sy")}));
}

TEST_CASE("nested bundles are flattened with their time tags", "[osc]")
{
    const Bytes a = *encode(sym("/a"));
    const Bytes b = *encode(sym("/b"));
    const Bytes c = *encode(sym("/c"));
    const Timestamp t1{1'700'000'000'000'000'000};
    const Bytes inner = encode_bundle(wall_to_timetag(t1), std::vector<Bytes>{b});
    const Bytes outer = encode_bundle(TimeTag{}, std::vector<Bytes>{a, inner, c}); // "immediately"
    const auto got = decode_timed(outer);
    REQUIRE(got.has_value());
    REQUIRE(got->size() == 3);
    REQUIRE((*got)[0] == std::pair{std::optional<Timestamp>{}, Value::list({sym("/a")})});
    REQUIRE((*got)[1].second == Value::list({sym("/b")}));
    REQUIRE((*got)[1].first);
    REQUIRE(std::abs((*got)[1].first->ns_since_epoch - t1.ns_since_epoch) <= 1);
    REQUIRE(!(*got)[2].first);
}

TEST_CASE("time tags", "[osc]")
{
    REQUIRE(!timetag_to_wall(TimeTag{0, 1}));
    REQUIRE(!timetag_to_wall(TimeTag{0, 0}));
    const auto t = timetag_to_wall(TimeTag{2'208'988'800u + 10, 0x80000000u});
    REQUIRE(t->ns_since_epoch == 10'500'000'000);
    const Timestamp now{1'234'567'890'123'456'789};
    REQUIRE(std::abs(timetag_to_wall(wall_to_timetag(now))->ns_since_epoch - now.ns_since_epoch) <=
            1);
}

TEST_CASE("garbage is an error, never a crash", "[osc]")
{
    for (const Bytes &bad : {
             raw({}),
             raw({'x', 0, 0, 0}),                               // no leading slash
             raw({'/', 'a'}),                                   // unterminated
             raw({'/', 'a', 0, 0, 'i', 0, 0, 0}),               // tags without comma
             raw({'/', 'a', 0, 0, ',', 'i', 0, 0}),             // missing int
             raw({'/', 'a', 0, 0, ',', 'q', 0, 0}),             // unknown tag
             raw({'/', 'a', 0, 0, ',', '[', 0, 0}),             // unterminated array
             raw({'/', 'a', 0, 0, ',', 'b', 0, 0, 0, 0, 0, 9}), // blob longer than the packet
             raw({'#', 'b', 'u', 'n', 'd', 'l', 'e', 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 99}),
             raw({'#', 'b', 'u', 'n', 'd', 'l', 'e', 0, 0, 0}),
         }) {
        const auto r = decode(bad);
        REQUIRE(!r.has_value());
        REQUIRE(r.error().starts_with("bad OSC packet: "));
    }
}
