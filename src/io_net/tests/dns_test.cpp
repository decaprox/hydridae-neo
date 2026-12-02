// DNS messages for mDNS: round trips, compression, malformed packets.
#include "catch_amalgamated.hpp"
#include "hy/io_net/dns.hpp"

using namespace hy::io_net::dns;

TEST_CASE("service types", "[dns]")
{
    REQUIRE(service_type("_osc._udp") == "_osc._udp.local.");
    REQUIRE(service_type("_osc._udp.local.") == "_osc._udp.local.");
    REQUIRE(service_type("_osc._udp.local") == "_osc._udp.local.");
    REQUIRE(same_name("A.Local.", "a.local"));
    REQUIRE(!same_name("a.local", "b.local"));
}

TEST_CASE("a response round trip", "[dns]")
{
    Message m{true, {}, {}};
    m.records.push_back(Record{"_x._udp.local.", PTR, 120, "box._x._udp.local.", 0, {}, {}});
    m.records.push_back(Record{"box._x._udp.local.", SRV, 120, "box.local.", 9000, {}, {}});
    m.records.push_back(Record{"box._x._udp.local.", TXT, 120, {}, 0, {"role=engine", "v=1"}, {}});
    m.records.push_back(Record{"box.local.", A, 120, {}, 0, {}, {192, 168, 1, 7}});
    const auto back = decode(encode(m));
    REQUIRE(back.has_value());
    REQUIRE(back->response);
    REQUIRE(back->records.size() == 4);
    REQUIRE(back->records[0].target == "box._x._udp.local.");
    REQUIRE(back->records[1].port == 9000);
    REQUIRE(back->records[1].target == "box.local.");
    REQUIRE(back->records[2].txt == std::vector<std::string>{"role=engine", "v=1"});
    REQUIRE(back->records[3].a == std::array<std::uint8_t, 4>{192, 168, 1, 7});

    const auto q = decode(encode(Message{false, {{"_x._udp.local.", PTR}}, {}}));
    REQUIRE((!q->response && q->questions.size() == 1 && q->questions[0].name == "_x._udp.local."));
}

TEST_CASE("compressed names", "[dns]")
{
    // header, one answer: name "a.local." at 12, PTR whose target points back to it
    const Bytes msg = {0, 0,   0x84, 0,    0,     0,   0,   1,   0,   0, 0,
                       0, 1,   'a',  5,    'l',   'o', 'c', 'a', 'l', 0, // 12: a.local.
                       0, 12,  0,    1,    0,     0,   0,   120, 0,   4, // PTR IN ttl 120 len 4
                       2, 'b', 'c',  0xC0, 12 - 0}; // "bc." + pointer to 12 ... see below
    // the pointer must be the last two bytes of the rdata: fix the length to 5
    Bytes fixed = msg;
    fixed[30] = 5;
    fixed.back() = 12;
    const auto m = decode(fixed);
    REQUIRE(m.has_value());
    REQUIRE(m->records[0].name == "a.local.");
    REQUIRE(m->records[0].target == "bc.a.local.");
}

TEST_CASE("malformed packets are errors", "[dns]")
{
    REQUIRE(!decode(Bytes{0, 0, 0}).has_value());
    // a name pointer to itself
    const Bytes loop = {0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0xC0, 12};
    REQUIRE(!decode(loop).has_value());
    // record data longer than the packet
    const Bytes long_rdata = {0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 0,
                              0, 0, 1,    0, 1, 0, 0, 0, 1, 0, 9};
    REQUIRE(!decode(long_rdata).has_value());
}
