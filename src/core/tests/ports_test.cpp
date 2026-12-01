#include <string>

#include "catch_amalgamated.hpp"
#include "hy/core/ports.hpp"

using namespace hy;

namespace {
Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}
} // namespace

TEST_CASE("ports: PortType numbers and names", "[ports]")
{
    REQUIRE(static_cast<int>(PortType::Any) == 0);
    REQUIRE(static_cast<int>(PortType::Number) == 5);
    REQUIRE(static_cast<int>(PortType::Error) == 17);
    const char *names[] = {"any",      "bang",    "bool",   "int",   "float",     "number",
                           "quantity", "symbol",  "string", "list",  "dict",      "array",
                           "waveform", "digital", "image",  "bytes", "timestamp", "error"};
    for (int i = 0; i < 18; ++i) {
        const auto t = static_cast<PortType>(i);
        REQUIRE(port_type_name(t) == names[i]);
        REQUIRE(parse_port_type(names[i]) == t);
    }
    REQUIRE_FALSE(parse_port_type("nope").has_value());
    REQUIRE_FALSE(parse_port_type("Any").has_value());
}

TEST_CASE("ports: Policy names", "[ports]")
{
    REQUIRE(policy_name(Policy::HotCold) == "hot_cold");
    REQUIRE(policy_name(Policy::AllReady) == "all_ready");
    REQUIRE(policy_name(Policy::Any) == "any");
    REQUIRE(parse_policy("hot_cold") == Policy::HotCold);
    REQUIRE(parse_policy("all_ready") == Policy::AllReady);
    REQUIRE(parse_policy("any") == Policy::Any);
    REQUIRE_FALSE(parse_policy("hot").has_value());
    REQUIRE(Policy{} == Policy::HotCold); // default
}

TEST_CASE("ports: coerce rules (ADR-0003)", "[ports]")
{
    // Conversions
    REQUIRE(coerce(PortType::Float, I(2)) == F(2.0));
    REQUIRE(coerce(PortType::Float, Value::from(true)) == F(1.0));
    REQUIRE(coerce(PortType::Float, Value::from(false)) == F(0.0));
    REQUIRE(coerce(PortType::Float, Value::quantity(3.5, Symbol::intern("V"))) == F(3.5));
    REQUIRE(coerce(PortType::Int, Value::from(true)) == I(1));
    REQUIRE(coerce(PortType::Int, Value::from(false)) == I(0));

    // The converted value has the new type
    REQUIRE(coerce(PortType::Float, I(2))->get_if<double>() != nullptr);
    REQUIRE(coerce(PortType::Int, Value::from(true))->get_if<std::int64_t>() != nullptr);

    // Float does not become Int; the value comes back inside the error, unchanged
    const auto r = coerce(PortType::Int, F(1.5));
    REQUIRE_FALSE(r.has_value());
    REQUIRE(r.error().expected == PortType::Int);
    REQUIRE(r.error().value == F(1.5));

    // Number: unchanged
    for (const Value &v :
         {I(1), F(1.5), Value::from(true), Value::quantity(1, Symbol::intern("A"))}) {
        const auto n = coerce(PortType::Number, v);
        REQUIRE(n.has_value());
        REQUIRE(*n == v);
    }
    REQUIRE_FALSE(coerce(PortType::Number, Value::symbol("a")).has_value());
    REQUIRE_FALSE(coerce(PortType::Number, Value::bang()).has_value());

    // Any takes everything
    REQUIRE(coerce(PortType::Any, Value::bang()).has_value());
    REQUIRE(coerce(PortType::Any, Value::string("x")).has_value());
    REQUIRE(coerce(PortType::Any, Value::error("e")).has_value());

    // No other implicit conversions
    REQUIRE_FALSE(coerce(PortType::Bool, I(1)).has_value());
    REQUIRE_FALSE(coerce(PortType::Symbol, Value::string("a")).has_value());
    REQUIRE_FALSE(coerce(PortType::String, Value::symbol("a")).has_value());
    REQUIRE_FALSE(coerce(PortType::Quantity, F(1.0)).has_value());
    REQUIRE_FALSE(coerce(PortType::Float, Value::symbol("1")).has_value());
    REQUIRE_FALSE(coerce(PortType::Bang, I(0)).has_value());
}

TEST_CASE("ports: coerce accepts an exact type match for every type", "[ports]")
{
    const Waveform w{{}, 1.0, std::nullopt, Array::f64({})};
    const struct
    {
        PortType t;
        Value v;
    } cases[] = {
        {PortType::Bang, Value::bang()},
        {PortType::Bool, Value::from(true)},
        {PortType::Int, I(1)},
        {PortType::Float, F(1)},
        {PortType::Quantity, Value::quantity(1, Symbol::intern("V"))},
        {PortType::Symbol, Value::symbol("a")},
        {PortType::String, Value::string("a")},
        {PortType::List, Value::list({})},
        {PortType::Dict, Value::dict({})},
        {PortType::Array, Value::array(Array::i64({1}))},
        {PortType::Waveform, Value::waveform(w)},
        {PortType::Digital, Value::digital(Digital{})},
        {PortType::Image, Value::image(Image{})},
        {PortType::Bytes, Value::bytes({1})},
        {PortType::Timestamp, Value::timestamp(Timestamp{})},
        {PortType::Error, Value::error("e")},
    };
    for (const auto &c : cases) {
        INFO(port_type_name(c.t));
        const auto r = coerce(c.t, c.v);
        REQUIRE(r.has_value());
        REQUIRE(*r == c.v);
        // and every other specific type rejects it
        for (const auto &o : cases) {
            if (o.t == c.t || o.t == PortType::Float || o.t == PortType::Int)
                continue;
            REQUIRE_FALSE(coerce(o.t, c.v).has_value());
        }
    }
}

TEST_CASE("ports: Ports builder and NodeDoc", "[ports]")
{
    const Ports p = Ports()
                        .hot("in", PortType::Number, "value")
                        .cold("gain", PortType::Float)
                        .outlet("out", PortType::Float, "result");
    REQUIRE(p.inlets.size() == 2);
    REQUIRE(p.outlets.size() == 1);
    REQUIRE(p.inlets[0] == PortSpec{"in", PortType::Number, true, "value"});
    REQUIRE(p.inlets[1] == PortSpec{"gain", PortType::Float, false, ""});
    REQUIRE(p.outlets[0].hot == false);
    REQUIRE(p == Ports()
                     .hot("in", PortType::Number, "value")
                     .cold("gain", PortType::Float)
                     .outlet("out", PortType::Float, "result"));
    REQUIRE_FALSE(p == Ports());

    const NodeDoc d = NodeDoc("metro", "time", "Ticks.").alias("m").alias("tick").with_args("<ms>");
    REQUIRE(d.name == "metro");
    REQUIRE(d.category == "time");
    REQUIRE(d.description == "Ticks.");
    REQUIRE(d.aliases == std::vector<std::string>{"m", "tick"});
    REQUIRE(d.args == "<ms>");
    REQUIRE(NodeDoc("a", "b", "c").args.empty());
}
