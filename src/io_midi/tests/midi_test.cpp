// MIDI messages (port of the tests of rust:crates/hy-io-midi/src/lib.rs, plus midiparse).
#include "catch_amalgamated.hpp"
#include "hy/io_midi/midi.hpp"

using namespace hy;
using namespace hy::io_midi;

namespace {

Value I(std::int64_t i)
{
    return Value::from(i);
}
Value l(std::initializer_list<Value> xs)
{
    return Value::list(xs);
}
Value s(std::string_view x)
{
    return Value::symbol(x);
}

} // namespace

TEST_CASE("encode messages", "[midi]")
{
    REQUIRE(*encode(l({s("note"), I(60), I(100)})) == Bytes{0x90, 60, 100});
    REQUIRE(*encode(l({s("cc"), I(7), I(64), I(16)})) == Bytes{0xBF, 7, 64});
    REQUIRE(*encode(l({s("bend"), I(0)})) == Bytes{0xE0, 0, 64});
    REQUIRE(*encode(l({s("bend"), I(-9000), I(2)})) == Bytes{0xE1, 0, 0});
    REQUIRE(*encode(l({s("bend"), I(8191)})) == Bytes{0xE0, 0x7F, 0x7F});
    REQUIRE(*encode(l({s("off"), I(60)})) == Bytes{0x80, 60, 0});
    REQUIRE(*encode(l({s("pgm"), I(5), I(10)})) == Bytes{0xC9, 5});
    REQUIRE(*encode(l({I(0xF8)})) == Bytes{0xF8});
    REQUIRE(encode(l({s("note"), I(200), I(1)})).error() == "pitch 200 out of 0..127");
    REQUIRE(encode(l({s("cc"), I(1), I(1), I(17)})).error() == "channel 17 out of 1..16");
    REQUIRE(encode(l({s("note"), I(1)})).error() == "velocity expected");
    REQUIRE(encode(l({s("bend")})).error() == "bend value expected");
    REQUIRE(encode(l({s("sysex")})).error() == "unknown MIDI message `sysex`");
    REQUIRE(encode(l({I(256)})).error() == "byte expected, got `256`");
    REQUIRE(encode(I(1)).error() == "expected a list, got `1`");
}

TEST_CASE("port selection", "[midi]")
{
    const std::vector<std::string> names = {"Midi Through Port-0", "nanoKONTROL2"};
    REQUIRE(pick(names, std::nullopt) == 1u);
    REQUIRE(pick(names, "through") == 0u);
    REQUIRE(!pick(names, "launchpad"));
    REQUIRE(pick({"Midi Through Port-0"}, std::nullopt) == 0u);
    REQUIRE(!pick({}, std::nullopt));
}

TEST_CASE("midiparse splits by kind", "[midi]")
{
    const auto p = [](Value v) { return *parse(v); };
    auto n = p(l({I(0x91), I(60), I(100)}));
    REQUIRE((n.outlet == 0 && n.value == l({I(60), I(100), I(2)})));
    n = p(l({I(0x80), I(60), I(64)}));
    REQUIRE((n.outlet == 0 && n.value == l({I(60), I(0), I(1)})));
    n = p(l({I(0xB0), I(7), I(42)}));
    REQUIRE((n.outlet == 1 && n.value == l({I(7), I(42), I(1)})));
    n = p(l({I(0xC3), I(5)}));
    REQUIRE((n.outlet == 2 && n.value == l({I(5), I(4)})));
    n = p(l({I(0xE0), I(0), I(64)}));
    REQUIRE((n.outlet == 3 && n.value == l({I(0), I(1)})));
    n = p(l({I(0xA0), I(60), I(9)}));
    REQUIRE((n.outlet == 4 && n.value == l({I(60), I(9), I(1)})));
    n = p(l({I(0xD0), I(9)}));
    REQUIRE((n.outlet == 4 && n.value == l({I(9), I(1)})));
    n = p(Value::bytes({0xFA}));
    REQUIRE((n.outlet == 5 && n.value == s("start")));
    n = p(l({I(0xF0), I(1), I(0xF7)}));
    REQUIRE((n.outlet == 6 && n.value == l({I(0xF0), I(1), I(0xF7)})));
    REQUIRE(parse(l({})).error() ==
            "expected MIDI bytes, got ``"); // an empty list prints as nothing
    REQUIRE(!parse(s("note")).has_value());
}
