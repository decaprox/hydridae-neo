// Framing (port of the tests of rust:crates/hy-io-serial/src/framing.rs, plus cut and glued
// packets).
#include "catch_amalgamated.hpp"
#include "hy/io_serial/framing.hpp"

using namespace hy::io_serial;

namespace {

Bytes b(std::string_view s)
{
    return Bytes(s.begin(), s.end());
}

std::vector<Bytes> feed_one_by_one(Deframer &d, const Bytes &data)
{
    std::vector<Bytes> out;
    for (const std::uint8_t x : data)
        for (Bytes &f : d.push(std::span(&x, 1)))
            out.push_back(std::move(f));
    return out;
}

} // namespace

TEST_CASE("lines", "[framing]")
{
    Deframer d(Framing::Line);
    REQUIRE(d.push(b("hel")).empty());
    REQUIRE(d.push(b("lo\r\nwor")) == std::vector<Bytes>{b("hello")});
    REQUIRE(d.push(b("ld\n")) == std::vector<Bytes>{b("world")});
    REQUIRE(d.push(b("\n\r\n")) == std::vector<Bytes>{b(""), b("")});
}

TEST_CASE("slip round trip, split anywhere", "[framing]")
{
    const Bytes data = {1, 0xC0, 2, 0xDB, 3};
    const Bytes enc = slip_encode(data);
    REQUIRE(enc == Bytes{0xC0, 1, 0xDB, 0xDC, 2, 0xDB, 0xDD, 3, 0xC0});
    for (std::size_t cut = 0; cut <= enc.size(); ++cut) {
        Deframer d(Framing::Slip);
        auto frames = d.push(std::span(enc).first(cut));
        for (Bytes &f : d.push(std::span(enc).subspan(cut)))
            frames.push_back(std::move(f));
        REQUIRE(frames == std::vector<Bytes>{data});
    }
    Deframer d(Framing::Slip);
    REQUIRE(feed_one_by_one(d, enc) == std::vector<Bytes>{data});
}

TEST_CASE("glued slip packets come out one by one", "[framing]")
{
    Bytes glued = slip_encode(b("ab"));
    const Bytes second = slip_encode(b("cd"));
    glued.insert(glued.end(), second.begin(), second.end());
    Deframer d(Framing::Slip);
    REQUIRE(d.push(glued) == std::vector<Bytes>{b("ab"), b("cd")});
}

TEST_CASE("cobs round trip", "[framing]")
{
    std::vector<Bytes> cases = {{}, {0}, {1, 0, 2, 0, 0, 3}};
    Bytes long_run;
    for (int i = 0; i < 600; ++i)
        long_run.push_back(static_cast<std::uint8_t>(i % 255 + 1));
    cases.push_back(long_run);
    for (const Bytes &data : cases) {
        const Bytes enc = cobs_encode(data);
        REQUIRE(std::ranges::count(enc, 0) == 1); // only the delimiter is zero
        Deframer d(Framing::Cobs);
        REQUIRE(d.push(enc) == std::vector<Bytes>{data});
        Deframer d1(Framing::Cobs);
        REQUIRE(feed_one_by_one(d1, enc) == std::vector<Bytes>{data});
    }
    REQUIRE(cobs_encode(Bytes{0x11, 0, 0x22}) == Bytes{2, 0x11, 2, 0x22, 0});
}

TEST_CASE("a malformed cobs frame is dropped, the next one survives", "[framing]")
{
    REQUIRE(!cobs_decode(Bytes{5, 1}).has_value());
    Bytes stream = {5, 1, 0}; // claims 4 data bytes, has 1
    const Bytes ok = cobs_encode(b("ok"));
    stream.insert(stream.end(), ok.begin(), ok.end());
    Deframer d(Framing::Cobs);
    REQUIRE(d.push(stream) == std::vector<Bytes>{b("ok")});
}

TEST_CASE("raw passes chunks through", "[framing]")
{
    Deframer d(Framing::Raw);
    REQUIRE(d.push(b("xyz")) == std::vector<Bytes>{b("xyz")});
    REQUIRE(d.push(Bytes{}).empty());
}

TEST_CASE("framing names", "[framing]")
{
    REQUIRE(parse_framing("cobs") == Framing::Cobs);
    REQUIRE(!parse_framing("lines"));
}
