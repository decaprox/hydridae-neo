// SCPI (07 §4): resources, answers and the `scpi` node. Port of rust:crates/hy-io-scpi.
#pragma once

#include <chrono>
#include <expected>
#include <string>
#include <string_view>
#include <variant>

#include "hy/core/value.hpp"
#include "hy/engine/node.hpp"

namespace hy::io_scpi {

struct Tcp
{
    std::string host;
    std::uint16_t port = 5025;
    friend bool operator==(const Tcp &, const Tcp &) = default;
};
struct Usbtmc
{
    std::string path;
    friend bool operator==(const Usbtmc &, const Usbtmc &) = default;
};
using Resource = std::variant<Tcp, Usbtmc>;

/// `tcp:host[:port]` (5025) or `usbtmc:/dev/usbtmcN`.
std::expected<Resource, std::string> parse_resource(std::string_view s);

/// A number, a list of numbers, or the text without surrounding quotes.
Value parse_answer(std::string_view s);

/// Like Rust's `{:?}` of a Duration: `2s`, `300ms`, `1.5s`.
std::string duration_text(std::chrono::milliseconds d);

void register_nodes(Registry &registry);

} // namespace hy::io_scpi
