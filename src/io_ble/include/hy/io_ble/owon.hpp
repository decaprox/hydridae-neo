// OWON OW18B / OW18E / B35T+ / B41T+ notification packets (07 §4.1, docs/devices/ow18b.md). Port
// of rust:crates/hy-io-ble/src/owon.rs.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace hy::io_ble {

enum class Function {
    DcVolts,
    AcVolts,
    DcAmps,
    AcAmps,
    Ohms,
    Capacitance,
    Frequency,
    Percent,
    TempC,
    TempF,
    Diode,
    Continuity,
    Hfe,
    Ncv
};
std::string_view function_name(Function f) noexcept;
std::string_view function_unit(Function f) noexcept;

struct Reading
{
    Function function = Function::DcVolts;
    double value = 0;    // SI units
    std::string display; // as the meter shows it, e.g. "45.11 Ω"
    bool overload = false;
    std::uint16_t flags = 0;
};

/// A 6-byte packet; nullopt for anything else.
std::optional<Reading> decode(std::span<const std::uint8_t> packet);

} // namespace hy::io_ble
