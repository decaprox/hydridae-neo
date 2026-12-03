#include "hy/io_ble/owon.hpp"

#include <cmath>
#include <cstdio>
#include <limits>

namespace hy::io_ble {

std::string_view function_name(Function f) noexcept
{
    switch (f) {
    case Function::DcVolts:
        return "dc_volts";
    case Function::AcVolts:
        return "ac_volts";
    case Function::DcAmps:
        return "dc_amps";
    case Function::AcAmps:
        return "ac_amps";
    case Function::Ohms:
        return "ohms";
    case Function::Capacitance:
        return "capacitance";
    case Function::Frequency:
        return "frequency";
    case Function::Percent:
        return "percent";
    case Function::TempC:
        return "temp_c";
    case Function::TempF:
        return "temp_f";
    case Function::Diode:
        return "diode";
    case Function::Continuity:
        return "continuity";
    case Function::Hfe:
        return "hfe";
    case Function::Ncv:
        return "ncv";
    }
    return "";
}

std::string_view function_unit(Function f) noexcept
{
    switch (f) {
    case Function::DcVolts:
    case Function::AcVolts:
    case Function::Diode:
        return "V";
    case Function::DcAmps:
    case Function::AcAmps:
        return "A";
    case Function::Ohms:
    case Function::Continuity:
        return "Ω";
    case Function::Capacitance:
        return "F";
    case Function::Frequency:
        return "Hz";
    case Function::Percent:
        return "%";
    case Function::TempC:
        return "°C";
    case Function::TempF:
        return "°F";
    case Function::Hfe:
    case Function::Ncv:
        return "";
    }
    return "";
}

namespace {

std::string_view prefix(unsigned scale)
{
    switch (scale) {
    case 1:
        return "n";
    case 2:
        return "µ";
    case 3:
        return "m";
    case 5:
        return "k";
    case 6:
        return "M";
    default:
        return "";
    }
}

int exponent(unsigned scale)
{
    switch (scale) {
    case 1:
        return -9;
    case 2:
        return -6;
    case 3:
        return -3;
    case 5:
        return 3;
    case 6:
        return 6;
    default:
        return 0;
    }
}

std::string trim(std::string s)
{
    while (!s.empty() && s.back() == ' ')
        s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && s[i] == ' ')
        ++i;
    return s.substr(i);
}

} // namespace

std::optional<Reading> decode(std::span<const std::uint8_t> d)
{
    if (d.size() != 6)
        return std::nullopt;
    const unsigned w0 = d[0] | (d[1] << 8);
    const auto flags = static_cast<std::uint16_t>(d[2] | (d[3] << 8));
    const unsigned w2 = d[4] | (d[5] << 8);
    const unsigned code = (w0 >> 6) & 0x0F;
    if (code > 13)
        return std::nullopt;
    const auto function = static_cast<Function>(code);
    const unsigned scale = (w0 >> 3) & 0x07;
    const int decimals = static_cast<int>(w0 & 0x07);
    const unsigned magnitude = w2 & 0x7FFF;
    const bool negative = w2 & 0x8000;
    const std::string pre(prefix(scale)), unit(function_unit(function));
    Reading r;
    r.function = function;
    r.flags = flags;
    if (magnitude == 0x7FFF) {
        r.value = negative ? -std::numeric_limits<double>::infinity()
                           : std::numeric_limits<double>::infinity();
        r.display = trim("OL " + pre + unit);
        r.overload = true;
        return r;
    }
    const double shown = magnitude / std::pow(10.0, decimals) * (negative ? -1.0 : 1.0);
    r.value = shown * std::pow(10.0, exponent(scale));
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, shown);
    r.display = trim(std::string(buf) + " " + pre + unit);
    return r;
}

} // namespace hy::io_ble
