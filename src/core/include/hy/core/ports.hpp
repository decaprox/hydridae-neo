// Port types, firing policies, port lists and node documentation (02-core §5, ADR-0002/0003).
#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/value.hpp"

namespace hy {

/// Expected type of a port. Typing is soft. The numbers are the protocol numbers: DO NOT CHANGE.
enum class PortType : std::uint8_t {
    Any,
    Bang,
    Bool,
    Int,
    Float,
    Number, // Int | Float | Bool | Quantity
    Quantity,
    Symbol,
    String,
    List,
    Dict,
    Array,
    Waveform,
    Digital,
    Image,
    Bytes,
    Timestamp,
    Error
};

/// "any" "bang" "bool" "int" "float" "number" "quantity" "symbol" "string" "list" "dict" "array"
/// "waveform" "digital" "image" "bytes" "timestamp" "error".
std::string_view port_type_name(PortType t) noexcept;
std::optional<PortType> parse_port_type(std::string_view name) noexcept;

/// `coerce` failed: the value comes back unchanged.
struct TypeMismatch
{
    PortType expected;
    Value value;
};

/// Checks `v` against `t` and applies the implicit conversions of ADR-0003:
/// Int/Bool/Quantity -> Float, Bool -> Int. Float does not become Int.
std::expected<Value, TypeMismatch> coerce(PortType t, Value v);

/// When a node fires (ADR-0002). Numbers are the protocol numbers.
enum class Policy : std::uint8_t { HotCold, AllReady, Any };

/// "hot_cold" "all_ready" "any".
std::string_view policy_name(Policy p) noexcept;
std::optional<Policy> parse_policy(std::string_view name) noexcept;

struct PortSpec
{
    std::string name;
    PortType ty = PortType::Any;
    bool hot = false; // meaningful only for inlets under Policy::HotCold
    std::string description;
    friend bool operator==(const PortSpec &, const PortSpec &) = default;
};

/// Inlets and outlets of a node instance. Builder: `Ports().hot("in", PortType::Any, "…")…`.
struct Ports
{
    std::vector<PortSpec> inlets;
    std::vector<PortSpec> outlets;

    Ports hot(this Ports self, std::string_view name, PortType ty,
              std::string_view description = {})
    {
        self.inlets.push_back({std::string(name), ty, true, std::string(description)});
        return self;
    }
    Ports cold(this Ports self, std::string_view name, PortType ty,
               std::string_view description = {})
    {
        self.inlets.push_back({std::string(name), ty, false, std::string(description)});
        return self;
    }
    Ports outlet(this Ports self, std::string_view name, PortType ty,
                 std::string_view description = {})
    {
        self.outlets.push_back({std::string(name), ty, false, std::string(description)});
        return self;
    }
    friend bool operator==(const Ports &, const Ports &) = default;
};

/// One value a parameter of a node can take, offered to the user (a MIDI port, a serial device, a
/// camera): what goes into the patch and how it is shown.
struct Choice
{
    std::string value;
    std::string label; // empty: the value
    friend bool operator==(const Choice &, const Choice &) = default;
};

/// The choices for one parameter of a node type: `param` is the index of an argument ("0") or
/// `@` and the name of an attribute ("@source").
struct ParamChoices
{
    std::string param;
    std::vector<Choice> items;
    friend bool operator==(const ParamChoices &, const ParamChoices &) = default;
};

/// Static documentation of a node type.
struct NodeDoc
{
    std::string name;
    std::vector<std::string> aliases;
    std::string category;
    std::string description;
    std::string args; // argument syntax, e.g. "<interval-ms>"

    NodeDoc() = default;
    NodeDoc(std::string_view name_, std::string_view category_, std::string_view description_)
        : name(name_)
        , category(category_)
        , description(description_)
    {}
    NodeDoc alias(this NodeDoc self, std::string_view a)
    {
        self.aliases.emplace_back(a);
        return self;
    }
    NodeDoc with_args(this NodeDoc self, std::string_view syntax)
    {
        self.args = syntax;
        return self;
    }
    friend bool operator==(const NodeDoc &, const NodeDoc &) = default;
};

} // namespace hy
