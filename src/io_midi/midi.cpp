#include "hy/io_midi/midi.hpp"

#include <algorithm>
#include <cctype>

namespace hy::io_midi {

namespace {

std::optional<std::int64_t> num(const Value *v)
{
    if (!v || !v->is_number())
        return std::nullopt;
    return v->to_i64_lossy();
}

std::string lower(std::string_view s)
{
    std::string out(s);
    for (char &c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

} // namespace

std::expected<Bytes, std::string> encode(const Value &v)
{
    const ListPtr *lp = v.get_if<ListPtr>();
    if (!lp || !*lp)
        return std::unexpected("expected a list, got `" + to_string(v) + "`");
    const std::vector<Value> &items = **lp;
    const auto at = [&items](std::size_t i) -> const Value * {
        return i < items.size() ? &items[i] : nullptr;
    };
    const auto ch = [&](std::size_t i) -> std::expected<std::uint8_t, std::string> {
        const std::int64_t c = num(at(i)).value_or(1);
        if (c >= 1 && c <= 16)
            return static_cast<std::uint8_t>(c - 1);
        return std::unexpected("channel " + std::to_string(c) + " out of 1..16");
    };
    const auto b7 = [&](std::size_t i,
                        std::string_view what) -> std::expected<std::uint8_t, std::string> {
        const auto x = num(at(i));
        if (!x)
            return std::unexpected(std::string(what) + " expected");
        if (*x < 0 || *x > 127)
            return std::unexpected(std::string(what) + " " + std::to_string(*x) + " out of 0..127");
        return static_cast<std::uint8_t>(*x);
    };
    const Symbol *head = items.empty() ? nullptr : items[0].get_if<Symbol>();
    if (!head) {
        Bytes out;
        for (const Value &b : items) {
            const auto x = num(&b);
            if (!x || *x < 0 || *x > 255)
                return std::unexpected("byte expected, got `" + to_string(b) + "`");
            out.push_back(static_cast<std::uint8_t>(*x));
        }
        return out;
    }
    const std::string_view kind = head->view();
    // Errors come in the order Rust evaluates the vec! elements: status (channel) first.
    if (kind == "note" || kind == "cc") {
        auto c = ch(3);
        if (!c)
            return std::unexpected(c.error());
        auto a = b7(1, kind == "note" ? "pitch" : "controller");
        if (!a)
            return std::unexpected(a.error());
        auto b = b7(2, kind == "note" ? "velocity" : "value");
        if (!b)
            return std::unexpected(b.error());
        return Bytes{static_cast<std::uint8_t>((kind == "note" ? 0x90 : 0xB0) | *c), *a, *b};
    }
    if (kind == "off") {
        auto c = ch(3);
        if (!c)
            return std::unexpected(c.error());
        auto p = b7(1, "pitch");
        if (!p)
            return std::unexpected(p.error());
        return Bytes{static_cast<std::uint8_t>(0x80 | *c), *p, b7(2, "velocity").value_or(0)};
    }
    if (kind == "pgm") {
        auto c = ch(2);
        if (!c)
            return std::unexpected(c.error());
        auto p = b7(1, "program");
        if (!p)
            return std::unexpected(p.error());
        return Bytes{static_cast<std::uint8_t>(0xC0 | *c), *p};
    }
    if (kind == "bend") {
        const auto x = num(at(1));
        if (!x)
            return std::unexpected("bend value expected");
        const std::int64_t b = std::clamp<std::int64_t>(*x, -8192, 8191) + 8192;
        auto c = ch(2);
        if (!c)
            return std::unexpected(c.error());
        return Bytes{static_cast<std::uint8_t>(0xE0 | *c), static_cast<std::uint8_t>(b & 0x7F),
                     static_cast<std::uint8_t>(b >> 7)};
    }
    return std::unexpected("unknown MIDI message `" + std::string(kind) + "`");
}

std::expected<Parsed, std::string> parse(const Value &v)
{
    Bytes b;
    bool ok = false;
    if (const ListPtr *l = v.get_if<ListPtr>(); l && *l) {
        ok = true;
        for (const Value &x : **l) {
            const auto n = num(&x);
            if (!n || *n < 0 || *n > 255) {
                ok = false;
                break;
            }
            b.push_back(static_cast<std::uint8_t>(*n));
        }
    } else if (const BytesPtr *bp = v.get_if<BytesPtr>(); bp && *bp) {
        ok = true;
        b = **bp;
    }
    if (!ok || b.empty())
        return std::unexpected("expected MIDI bytes, got `" + to_string(v) + "`");
    const auto i = [](std::uint8_t x) { return Value::from(std::int64_t{x}); };
    const Value ch = Value::from(std::int64_t{b[0] & 0x0F} + 1);
    const auto get = [&b](std::size_t k) -> std::uint8_t { return k < b.size() ? b[k] : 0; };
    const std::uint8_t s = b[0];
    if (s >= 0x80 && s <= 0x8F)
        return Parsed{0, Value::list({i(get(1)), Value::from(0), ch})};
    if (s >= 0x90 && s <= 0x9F)
        return Parsed{0, Value::list({i(get(1)), i(get(2)), ch})};
    if (s >= 0xA0 && s <= 0xAF)
        return Parsed{4, Value::list({i(get(1)), i(get(2)), ch})};
    if (s >= 0xB0 && s <= 0xBF)
        return Parsed{1, Value::list({i(get(1)), i(get(2)), ch})};
    if (s >= 0xC0 && s <= 0xCF)
        return Parsed{2, Value::list({i(get(1)), ch})};
    if (s >= 0xD0 && s <= 0xDF)
        return Parsed{4, Value::list({i(get(1)), ch})};
    if (s >= 0xE0 && s <= 0xEF) {
        const std::int64_t bend = ((std::int64_t{get(2)} << 7) | get(1)) - 8192;
        return Parsed{3, Value::list({Value::from(bend), ch})};
    }
    switch (s) {
    case 0xF8:
        return Parsed{5, Value::symbol("clock")};
    case 0xFA:
        return Parsed{5, Value::symbol("start")};
    case 0xFB:
        return Parsed{5, Value::symbol("continue")};
    case 0xFC:
        return Parsed{5, Value::symbol("stop")};
    default:
        return Parsed{6, v};
    }
}

std::optional<std::size_t> pick(const std::vector<std::string> &names,
                                const std::optional<std::string> &want)
{
    if (want) {
        const std::string w = lower(*want);
        for (std::size_t i = 0; i < names.size(); ++i)
            if (lower(names[i]).find(w) != std::string::npos)
                return i;
        return std::nullopt;
    }
    for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i].find("Midi Through") == std::string::npos)
            return i;
    if (!names.empty())
        return 0;
    return std::nullopt;
}

} // namespace hy::io_midi
