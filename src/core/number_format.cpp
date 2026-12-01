#include "hy/core/number_format.hpp"

#include <charconv>
#include <cmath>
#include <string_view>

namespace hy {
namespace {

// Shortest round-trip digits of a finite positive number: value = d.ddd * 10^exp10.
struct Shortest
{
    std::string digits; // no dot, no trailing zeros except a lone "0"
    int exp10 = 0;
};

template <class F>
Shortest shortest(F x)
{
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, x, std::chars_format::scientific);
    const std::string_view s(buf, static_cast<std::size_t>(r.ptr - buf));
    const auto e = s.find('e');
    Shortest out;
    for (char c : s.substr(0, e)) {
        if (c != '.')
            out.digits.push_back(c);
    }
    std::string_view ex = s.substr(e + 1);
    if (!ex.empty() && ex.front() == '+')
        ex.remove_prefix(1);
    std::from_chars(ex.data(), ex.data() + ex.size(), out.exp10);
    return out;
}

std::string decimal(const Shortest &sh, bool dot0)
{
    const std::string &d = sh.digits;
    const int n = static_cast<int>(d.size());
    std::string out;
    if (sh.exp10 >= 0) {
        if (n <= sh.exp10 + 1) {
            out = d;
            out.append(static_cast<std::size_t>(sh.exp10 + 1 - n), '0');
            if (dot0)
                out += ".0";
        } else {
            out.assign(d, 0, static_cast<std::size_t>(sh.exp10 + 1));
            out.push_back('.');
            out.append(d, static_cast<std::size_t>(sh.exp10 + 1));
        }
    } else {
        out = "0.";
        out.append(static_cast<std::size_t>(-sh.exp10 - 1), '0');
        out += d;
    }
    return out;
}

std::string scientific(const Shortest &sh, bool plus)
{
    std::string out(1, sh.digits[0]);
    if (sh.digits.size() > 1) {
        out.push_back('.');
        out.append(sh.digits, 1);
    }
    out.push_back('e');
    if (sh.exp10 >= 0 && plus)
        out.push_back('+');
    out += std::to_string(sh.exp10);
    return out;
}

// Non-finite text of Rust's Debug/Display; empty for finite numbers.
std::string non_finite(double x)
{
    if (std::isnan(x))
        return "NaN";
    if (std::isinf(x))
        return x < 0 ? "-inf" : "inf";
    return {};
}

template <class F>
std::string json_impl(F x, int lo, int hi)
{
    const bool neg = std::signbit(x);
    std::string out = neg ? "-" : "";
    if (x == 0)
        return out + "0.0";
    const Shortest sh = shortest(neg ? -x : x);
    out += (sh.exp10 >= lo && sh.exp10 <= hi) ? decimal(sh, true) : scientific(sh, true);
    return out;
}

} // namespace

std::string fmt_display(double x)
{
    if (auto s = non_finite(x); !s.empty())
        return s;
    const bool neg = std::signbit(x);
    std::string out = neg ? "-" : "";
    if (x == 0)
        return out + "0";
    return out + decimal(shortest(neg ? -x : x), false);
}

std::string fmt_debug(double x)
{
    if (auto s = non_finite(x); !s.empty())
        return s;
    const bool neg = std::signbit(x);
    std::string out = neg ? "-" : "";
    if (x == 0)
        return out + "0.0";
    const Shortest sh = shortest(neg ? -x : x);
    out += (sh.exp10 >= -4 && sh.exp10 <= 15) ? decimal(sh, true) : scientific(sh, false);
    return out;
}

std::optional<std::string> fmt_json(double x)
{
    if (!std::isfinite(x))
        return std::nullopt;
    return json_impl(x, -5, 15);
}

std::optional<std::string> fmt_json(float x)
{
    if (!std::isfinite(x))
        return std::nullopt;
    return json_impl(x, -6, 12);
}

} // namespace hy
