#include "hy/core/ports.hpp"

#include <array>

namespace hy {
namespace {

constexpr std::array<std::string_view, 18> type_names{
    "any",  "bang", "bool",  "int",      "float",   "number", "quantity", "symbol",    "string",
    "list", "dict", "array", "waveform", "digital", "image",  "bytes",    "timestamp", "error"};

constexpr std::array<std::string_view, 3> policy_names{"hot_cold", "all_ready", "any"};

// Value::index() of the alternative a PortType expects exactly (-1: not a plain match).
constexpr int exact_index(PortType t) noexcept
{
    switch (t) {
    case PortType::Bang:
        return 0;
    case PortType::Bool:
        return 1;
    case PortType::Int:
        return 2;
    case PortType::Float:
        return 3;
    case PortType::Quantity:
        return 4;
    case PortType::Symbol:
        return 5;
    case PortType::String:
        return 6;
    case PortType::List:
        return 7;
    case PortType::Dict:
        return 8;
    case PortType::Array:
        return 9;
    case PortType::Waveform:
        return 10;
    case PortType::Digital:
        return 11;
    case PortType::Image:
        return 12;
    case PortType::Bytes:
        return 13;
    case PortType::Timestamp:
        return 14;
    case PortType::Error:
        return 15;
    default:
        return -1;
    }
}

} // namespace

std::string_view port_type_name(PortType t) noexcept
{
    return type_names[static_cast<std::size_t>(t)];
}

std::optional<PortType> parse_port_type(std::string_view name) noexcept
{
    for (std::size_t i = 0; i < type_names.size(); ++i)
        if (type_names[i] == name)
            return static_cast<PortType>(i);
    return std::nullopt;
}

std::string_view policy_name(Policy p) noexcept
{
    return policy_names[static_cast<std::size_t>(p)];
}

std::optional<Policy> parse_policy(std::string_view name) noexcept
{
    for (std::size_t i = 0; i < policy_names.size(); ++i)
        if (policy_names[i] == name)
            return static_cast<Policy>(i);
    return std::nullopt;
}

std::expected<Value, TypeMismatch> coerce(PortType t, Value v)
{
    if (t == PortType::Any)
        return v;
    if (t == PortType::Number) {
        if (v.is_number())
            return v;
    } else if (static_cast<int>(v.index()) == exact_index(t)) {
        return v;
    } else if (t == PortType::Float &&
               (v.get_if<std::int64_t>() || v.get_if<bool>() || v.get_if<Quantity>())) {
        return Value::from(v.as_f64().value_or(0.0));
    } else if (t == PortType::Int) {
        if (const bool *b = v.get_if<bool>())
            return Value::from(std::int64_t{*b ? 1 : 0});
    }
    return std::unexpected(TypeMismatch{t, std::move(v)});
}

} // namespace hy
