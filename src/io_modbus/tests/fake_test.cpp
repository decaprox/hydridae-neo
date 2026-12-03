// A fake Modbus TCP server (port of rust:crates/hy-io-modbus/tests/fake.rs: holding registers
// with fc 3, 4, 6, 16; anything else is an exception), plus the parsing tests of its lib.rs.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <bit>
#include <thread>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_modbus/modbus.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::io_modbus;
using namespace std::chrono_literals;

namespace {

class FakeServer
{
public:
    FakeServer()
    {
        regs_.fill(0);
        regs_[10] = 1234;
        const std::uint32_t f = std::bit_cast<std::uint32_t>(21.5f);
        regs_[20] = static_cast<std::uint16_t>(f >> 16);
        regs_[21] = static_cast<std::uint16_t>(f);
        regs_[40] = 0xFFFF;
        regs_[41] = 0xFFFE;
        fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(fd_, reinterpret_cast<sockaddr *>(&a), sizeof a);
        ::listen(fd_, 4);
        socklen_t len = sizeof a;
        ::getsockname(fd_, reinterpret_cast<sockaddr *>(&a), &len);
        port_ = ntohs(a.sin_port);
        thread_ = std::thread([this] { run(); });
    }
    ~FakeServer()
    {
        stop_ = true;
        thread_.join();
        ::close(fd_);
    }
    std::uint16_t port() const { return port_; }

private:
    bool read_exact(int c, std::uint8_t *p, std::size_t n)
    {
        std::size_t got = 0;
        while (got < n && !stop_) {
            pollfd pf{c, POLLIN, 0};
            if (::poll(&pf, 1, 50) <= 0)
                continue;
            const auto k = ::recv(c, p + got, n - got, 0);
            if (k <= 0)
                return false;
            got += static_cast<std::size_t>(k);
        }
        return got == n;
    }
    void run()
    {
        while (!stop_) {
            pollfd p{fd_, POLLIN, 0};
            if (::poll(&p, 1, 50) <= 0)
                continue;
            const int c = ::accept(fd_, nullptr, nullptr);
            if (c >= 0) {
                serve(c);
                ::close(c);
            }
        }
    }
    void serve(int c)
    {
        while (!stop_) {
            std::uint8_t hdr[7];
            if (!read_exact(c, hdr, 7))
                return;
            const std::size_t len = ((std::size_t{hdr[4]} << 8) | hdr[5]) - 1;
            std::vector<std::uint8_t> pdu(len);
            if (!read_exact(c, pdu.data(), len))
                return;
            const std::size_t addr = (std::size_t{pdu[1]} << 8) | pdu[2];
            const std::uint16_t val = static_cast<std::uint16_t>((pdu[3] << 8) | pdu[4]);
            std::vector<std::uint8_t> resp;
            if ((pdu[0] == 3 || pdu[0] == 4) && addr == 99) {
                continue; // never answers: a timeout
            } else if (pdu[0] == 3 || pdu[0] == 4) {
                resp = {pdu[0], static_cast<std::uint8_t>(val * 2)};
                for (std::size_t i = addr; i < addr + val; ++i) {
                    resp.push_back(static_cast<std::uint8_t>(regs_[i] >> 8));
                    resp.push_back(static_cast<std::uint8_t>(regs_[i]));
                }
            } else if (pdu[0] == 6) {
                regs_[addr] = val;
                resp = pdu;
            } else if (pdu[0] == 16) {
                for (std::size_t i = 0; i < val; ++i)
                    regs_[addr + i] =
                        static_cast<std::uint16_t>((pdu[6 + 2 * i] << 8) | pdu[7 + 2 * i]);
                resp.assign(pdu.begin(), pdu.begin() + 5);
            } else {
                resp = {static_cast<std::uint8_t>(pdu[0] | 0x80), 1};
            }
            // reserved up front: GCC 16 at -O2 reports a false -Warray-bounds on growing a vector
            // built from the 4 header bytes
            std::vector<std::uint8_t> out;
            out.reserve(7 + resp.size());
            out.insert(out.end(), hdr, hdr + 4);
            const std::size_t n = resp.size() + 1;
            out.push_back(static_cast<std::uint8_t>(n >> 8));
            out.push_back(static_cast<std::uint8_t>(n));
            out.push_back(hdr[6]);
            out.insert(out.end(), resp.begin(), resp.end());
            ::send(c, out.data(), out.size(), MSG_NOSIGNAL);
        }
    }

    std::array<std::uint16_t, 128> regs_;
    int fd_ = -1;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

Registry registry()
{
    Registry r = nodes_std::make_registry();
    register_nodes(r);
    return r;
}

Value s(std::string_view x)
{
    return Value::symbol(x);
}
Value I(std::int64_t i)
{
    return Value::from(i);
}

} // namespace

TEST_CASE("parsing and types", "[modbus]")
{
    auto r = parse_request(Value::list({s("read"), s("holding"), I(100), I(2), s("f32")}));
    REQUIRE(
        (r->kind == Request::Kind::Holding && r->addr == 100 && r->count == 2 && r->ty == Ty::F32));
    r = parse_request(Value::list({s("write"), I(5), I(-1)}));
    REQUIRE((r->kind == Request::Kind::Write && r->values == std::vector<std::uint16_t>{0xFFFF}));
    REQUIRE(parse_request(Value::list({s("read"), s("nope"), I(1)})).error() ==
            "read what? holding, input, coils or discrete, got Some(\"nope\")");
    REQUIRE(parse_request(Value::list({s("blink")})).error() ==
            "unknown request Some(\"blink\"): read, write or coil");
    REQUIRE(parse_request(Value::list({s("write"), I(5)})).error() == "write needs a value");
    REQUIRE(parse_request(Value::list({s("write"), I(70000), I(1)})).error() ==
            "address expected (0..65535)");
    const std::uint32_t w = std::bit_cast<std::uint32_t>(1.5f);
    const std::uint16_t words[] = {static_cast<std::uint16_t>(w >> 16),
                                   static_cast<std::uint16_t>(w)};
    REQUIRE(decode_words(words, Ty::F32) == std::vector{Value::from(1.5)});
    const std::uint16_t minus1[] = {0xFFFF};
    REQUIRE(decode_words(minus1, Ty::I16) == std::vector{I(-1)});
    REQUIRE(*parse_resource("rtu:/dev/ttyUSB0:19200") == Resource{Rtu{"/dev/ttyUSB0", 19200}});
    REQUIRE(*parse_resource("rtu:/dev/ttyUSB0") == Resource{Rtu{"/dev/ttyUSB0", 9600}});
    REQUIRE(*parse_resource("tcp:plc") == Resource{Tcp{"plc", 502}});
}

TEST_CASE("modbus: every function against a fake server, in order", "[modbus]")
{
    FakeServer srv;
    Engine e(registry(), ClockMode::Real);
    const NodeId n = *e.add_node_text("modbus tcp:127.0.0.1:" + std::to_string(srv.port()));
    const auto out = testing::probe(e, n, 0);
    const auto labels = testing::probe(e, n, 1);
    for (const Value &req : {
             Value::list({s("read"), s("holding"), I(10)}),
             Value::list({s("read"), s("holding"), I(20), I(1), s("f32")}),
             Value::list({s("write"), I(30), I(-2)}),
             Value::list({s("read"), s("holding"), I(30), I(1), s("i16")}),
             Value::list({s("read"), s("input"), I(40), I(1), s("u32")}),
             Value::list({s("read"), s("holding"), I(40), I(1), s("i32")}),
             Value::list({s("write"), I(50), I(7), I(8)}),
             Value::list({s("read"), s("holding"), I(50), I(2)}),
         })
        e.send(PortRef{n, 0}, req);
    testing::wait_for(e, 5000ms, [&] { return out.len() >= 6; });
    REQUIRE(out.values() == std::vector{I(1234), Value::from(21.5), I(-2), I(4294967294), I(-2),
                                        Value::list({I(7), I(8)})});
    REQUIRE(labels.values() == std::vector{Value::string("holding 10"), Value::string("holding 20"),
                                           Value::string("holding 30"), Value::string("input 40"),
                                           Value::string("holding 40"),
                                           Value::string("holding 50")});
    REQUIRE(*e.node_status(n) == "connected");

    // coils (fc 1) are not implemented by the fake: an exception, the node stays usable
    e.send(PortRef{n, 0}, Value::list({s("read"), s("coils"), I(0)}));
    testing::wait_for(e, 3000ms, [&] { return e.node_error(n) != nullptr; });
    REQUIRE(e.node_error(n)->starts_with("coils 0: exception: "));
    e.send(PortRef{n, 0}, Value::list({s("read"), s("holding"), I(10)}));
    testing::wait_for(e, 3000ms, [&] { return out.len() >= 7; });
    REQUIRE(out.values().back() == I(1234));
}

TEST_CASE("modbus: a timeout, then a refused connection", "[modbus]")
{
    FakeServer srv;
    Engine e(registry(), ClockMode::Real);
    const NodeId n =
        *e.add_node_text("modbus tcp:127.0.0.1:" + std::to_string(srv.port()) + " @timeout 200");
    e.send(PortRef{n, 0}, Value::list({s("read"), s("holding"), I(99)}));
    testing::wait_for(e, 3000ms, [&] { return e.node_error(n) != nullptr; });
    REQUIRE(*e.node_error(n) == "holding 99: timeout");
    REQUIRE(*e.node_status(n) == "error");

    const NodeId dead = *e.add_node_text("modbus tcp:127.0.0.1:1");
    e.send(PortRef{dead, 0}, Value::list({s("read"), s("holding"), I(0)}));
    testing::wait_for(e, 6000ms, [&] { return e.node_error(dead) != nullptr; });
    REQUIRE(e.node_error(dead)->starts_with("connect 127.0.0.1:1: "));

    testing::Harness h(registry());
    REQUIRE(h.error(h.add("modbus"))->find("resource expected") != std::string::npos);
    REQUIRE(h.error(h.add("modbus tcp:x 300"))->find("unit must be 0..247") != std::string::npos);
}
