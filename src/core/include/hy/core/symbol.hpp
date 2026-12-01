// Interned immutable string (02-core §1): names, selectors, units.
#pragma once

#include <compare>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

namespace hy {

class Symbol
{
public:
    /// The empty symbol.
    Symbol() noexcept;

    /// Thread-safe. The returned symbol lives until the end of the process.
    static Symbol intern(std::string_view s);

    std::string_view view() const noexcept { return *p_; }
    bool empty() const noexcept { return p_->empty(); }

    friend bool operator==(Symbol a, Symbol b) noexcept { return a.p_ == b.p_; }
    /// Lexicographic by UTF-8 bytes (like `str::cmp` in Rust); the order of dict keys and patch
    /// fields.
    friend std::strong_ordering operator<=>(Symbol a, Symbol b) noexcept
    {
        if (a.p_ == b.p_)
            return std::strong_ordering::equal;
        const int c = a.p_->compare(*b.p_); // char_traits<char> compares as unsigned char
        return c < 0 ? std::strong_ordering::less : std::strong_ordering::greater;
    }

    std::size_t hash() const noexcept { return std::hash<const void *>{}(p_); }

private:
    explicit Symbol(const std::string *p) noexcept
        : p_(p)
    {}
    const std::string *p_;
};

using Unit = Symbol;

} // namespace hy

template <>
struct std::hash<hy::Symbol>
{
    std::size_t operator()(hy::Symbol s) const noexcept { return s.hash(); }
};
