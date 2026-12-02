// The DNS messages mDNS needs (RFC 1035, RFC 6762/6763), Qt-free: questions and PTR, SRV, TXT, A
// records; names with compression on reading.
#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hy::io_net::dns {

using Bytes = std::vector<std::uint8_t>;

enum Type : std::uint16_t { A = 1, PTR = 12, TXT = 16, AAAA = 28, SRV = 33, ANY = 255 };

struct Question
{
    std::string name;
    std::uint16_t type = PTR;
};

struct Record
{
    std::string name;
    std::uint16_t type = 0;
    std::uint32_t ttl = 120;
    std::string target;              // PTR, SRV
    std::uint16_t port = 0;          // SRV
    std::vector<std::string> txt;    // TXT: "key=value" strings
    std::array<std::uint8_t, 4> a{}; // A
};

struct Message
{
    bool response = false;
    std::vector<Question> questions;
    std::vector<Record> records; // answers, authority and additional, in order
};

Bytes encode(const Message &m);
std::expected<Message, std::string> decode(std::span<const std::uint8_t> data);

/// Case-insensitive comparison of DNS names, ignoring a trailing dot.
bool same_name(std::string_view a, std::string_view b) noexcept;

/// `_osc._udp` -> `_osc._udp.local.` (also accepts `….local` and `….local.`).
std::string service_type(std::string_view s);

} // namespace hy::io_net::dns
