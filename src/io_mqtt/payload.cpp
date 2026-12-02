#include "hy/io_mqtt/payload.hpp"

#include "hy/core/json.hpp"
#include "hy/core/number_format.hpp"

namespace hy::io_mqtt {

namespace {

bool valid_utf8(std::span<const std::uint8_t> s)
{
    std::size_t i = 0;
    while (i < s.size()) {
        const std::uint8_t c = s[i];
        std::size_t n = 0;
        std::uint32_t cp = 0;
        if (c < 0x80) {
            ++i;
            continue;
        }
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
        // overlong forms, surrogates, beyond U+10FFFF
        if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) ||
            (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
            return false;
        i += n + 1;
    }
    return true;
}

} // namespace

Value decode(std::span<const std::uint8_t> payload)
{
    const std::string_view text(reinterpret_cast<const char *>(payload.data()), payload.size());
    if (auto v = value_from_json_text(text))
        return std::move(*v);
    if (valid_utf8(payload))
        return Value::string(text);
    return Value::bytes(std::vector<std::uint8_t>(payload.begin(), payload.end()));
}

std::expected<std::vector<std::uint8_t>, std::string> encode(const Value &v)
{
    const auto bytes = [](std::string_view s) {
        return std::vector<std::uint8_t>(s.begin(), s.end());
    };
    if (const Symbol *s = v.get_if<Symbol>())
        return bytes(s->view());
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? bytes(**s) : std::vector<std::uint8_t>{};
    if (const BytesPtr *b = v.get_if<BytesPtr>())
        return *b ? **b : std::vector<std::uint8_t>{};
    if (v.get_if<Bang>())
        return std::vector<std::uint8_t>{};
    if (const Quantity *q = v.get_if<Quantity>())
        return bytes(fmt_display(q->value));
    auto j = value_to_json_text(v);
    if (!j)
        return std::unexpected(j.error().message);
    return bytes(*j);
}

bool topic_matches(std::string_view filter, std::string_view topic)
{
    while (true) {
        const auto fs = filter.find('/');
        const auto ts = topic.find('/');
        const std::string_view f = filter.substr(0, fs);
        const std::string_view t = topic.substr(0, ts);
        if (f == "#")
            return true;
        if (f != "+" && f != t)
            return false;
        if (fs == std::string_view::npos || ts == std::string_view::npos)
            return fs == std::string_view::npos && ts == std::string_view::npos;
        filter.remove_prefix(fs + 1);
        topic.remove_prefix(ts + 1);
    }
}

} // namespace hy::io_mqtt
