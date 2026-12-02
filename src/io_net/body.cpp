#include "hy/io_net/body.hpp"

#include "hy/core/json.hpp"

namespace hy::io_net {

bool valid_utf8(std::span<const std::uint8_t> s) noexcept
{
    std::size_t i = 0;
    while (i < s.size()) {
        const std::uint8_t c = s[i];
        if (c < 0x80) {
            ++i;
            continue;
        }
        std::size_t n = 0;
        std::uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            n = 1;
            cp = c & 0x1Fu;
        } else if ((c & 0xF0) == 0xE0) {
            n = 2;
            cp = c & 0x0Fu;
        } else if ((c & 0xF8) == 0xF0) {
            n = 3;
            cp = c & 0x07u;
        } else {
            return false;
        }
        for (std::size_t k = 1; k <= n; ++k) {
            if (i + k >= s.size() || (s[i + k] & 0xC0) != 0x80)
                return false;
            cp = (cp << 6) | (s[i + k] & 0x3Fu);
        }
        if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) ||
            (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
            return false;
        i += n + 1;
    }
    return true;
}

Value decode_body(std::span<const std::uint8_t> bytes)
{
    const std::string_view text(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    if (auto v = value_from_json_text(text))
        return std::move(*v);
    if (valid_utf8(bytes))
        return Value::string(text);
    return Value::bytes(Bytes(bytes.begin(), bytes.end()));
}

std::expected<Body, std::string> encode_body(const Value &v)
{
    const auto raw = [](std::string_view s) { return Body{Bytes(s.begin(), s.end()), false}; };
    if (const Symbol *s = v.get_if<Symbol>())
        return raw(s->view());
    if (const StringPtr *s = v.get_if<StringPtr>())
        return raw(*s ? std::string_view(**s) : std::string_view{});
    if (const BytesPtr *b = v.get_if<BytesPtr>())
        return Body{*b ? **b : Bytes{}, false};
    auto j = value_to_json_text(v);
    if (!j)
        return std::unexpected(j.error().message);
    return Body{Bytes(j->begin(), j->end()), true};
}

} // namespace hy::io_net
