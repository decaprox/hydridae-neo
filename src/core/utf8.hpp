// Internal UTF-8 helpers shared by text.cpp and subpatch.cpp (not installed).
#pragma once

#include <cstddef>
#include <string_view>

namespace hy::detail {

struct Cp
{
    char32_t cp; // 0xFFFFFFFF for an invalid byte (treated as a plain non-space character)
    std::size_t len;
};

/// Decodes the character at byte `i` (must be < s.size()).
inline Cp decode_utf8(std::string_view s, std::size_t i)
{
    const auto b = static_cast<unsigned char>(s[i]);
    if (b < 0x80)
        return {b, 1};
    std::size_t n = 0;
    char32_t cp = 0;
    if ((b & 0xE0) == 0xC0) {
        n = 2;
        cp = b & 0x1F;
    } else if ((b & 0xF0) == 0xE0) {
        n = 3;
        cp = b & 0x0F;
    } else if ((b & 0xF8) == 0xF0) {
        n = 4;
        cp = b & 0x07;
    } else {
        return {0xFFFFFFFF, 1};
    }
    if (i + n > s.size())
        return {0xFFFFFFFF, 1};
    for (std::size_t k = 1; k < n; ++k) {
        const auto c = static_cast<unsigned char>(s[i + k]);
        if ((c & 0xC0) != 0x80)
            return {0xFFFFFFFF, 1};
        cp = (cp << 6) | (c & 0x3F);
    }
    return {cp, n};
}

/// Rust `char::is_whitespace` (Unicode White_Space).
inline bool is_space(char32_t c)
{
    return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
           c == 0x205F || c == 0x3000;
}

/// Approximation of Rust `char::is_alphanumeric`: exact for ASCII; outside ASCII every character is
/// taken as a letter or digit except white space and the common punctuation and symbol blocks
/// (Latin-1 punctuation, General Punctuation, CJK punctuation, arrows, math, box drawing, emoji).
inline bool is_alnum_approx(char32_t c)
{
    if (c < 0x80)
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (c == 0xFFFFFFFF || is_space(c))
        return false;
    if (c >= 0xA1 && c <= 0xBF)
        return c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA ||
               (c >= 0xBC && c <= 0xBE);
    if (c == 0xD7 || c == 0xF7)
        return false;
    if (c >= 0x2010 && c <= 0x2BFF) // punctuation, symbols, arrows, math, box drawing, dingbats
        return false;
    if (c >= 0x3001 && c <= 0x303F) // CJK punctuation
        return false;
    if (c >= 0x1F000 && c <= 0x1FAFF) // emoji and pictographs
        return false;
    return true;
}

} // namespace hy::detail
