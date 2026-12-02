// Modbus (07 §4): resources, requests, register words, and the `modbus` node (libmodbus on a
// thread of the node). Port of rust:crates/hy-io-modbus.
#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "hy/core/value.hpp"
#include "hy/engine/node.hpp"

namespace hy::io_modbus {

struct Tcp
{
    std::string host;
    std::uint16_t port = 502;
    friend bool operator==(const Tcp &, const Tcp &) = default;
};
struct Rtu
{
    std::string path;
    std::uint32_t baud = 9600;
    friend bool operator==(const Rtu &, const Rtu &) = default;
};
using Resource = std::variant<Tcp, Rtu>;

std::expected<Resource, std::string> parse_resource(std::string_view s);

enum class Ty { U16, I16, U32, I32, F32 };

/// Words to values; 32-bit types take the high word first.
std::vector<Value> decode_words(std::span<const std::uint16_t> words, Ty ty);

struct Request
{
    enum class Kind { Holding, Input, Coils, Discrete, Write, Coil } kind = Kind::Holding;
    std::uint16_t addr = 0;
    std::uint16_t count = 1;
    Ty ty = Ty::U16;
    std::vector<std::uint16_t> values; // Write
    bool on = false;                   // Coil
    friend bool operator==(const Request &, const Request &) = default;

    /// `holding 100`, `write 5`, …
    std::string label() const;
};

std::expected<Request, std::string> parse_request(const Value &v);

void register_nodes(Registry &registry);

} // namespace hy::io_modbus
