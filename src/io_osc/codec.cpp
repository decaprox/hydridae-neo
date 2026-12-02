#include "hy/io_osc/codec.hpp"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace hy::io_osc {

namespace {

constexpr std::int64_t ntp_to_unix = 2'208'988'800;
constexpr int max_depth = 32;

// ------------------------------------------------------------------------------------ reading

class Reader
{
public:
    explicit Reader(std::span<const std::uint8_t> d) noexcept
        : d_(d)
    {}
    std::size_t left() const noexcept { return d_.size() - at_; }
    bool done() const noexcept { return at_ >= d_.size(); }

    std::expected<std::uint32_t, std::string> u32()
    {
        if (left() < 4)
            return std::unexpected("truncated");
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
            v = (v << 8) | d_[at_++];
        return v;
    }
    std::expected<std::uint64_t, std::string> u64()
    {
        auto hi = u32();
        if (!hi)
            return std::unexpected(hi.error());
        auto lo = u32();
        if (!lo)
            return std::unexpected(lo.error());
        return (std::uint64_t{*hi} << 32) | *lo;
    }
    /// A NUL-terminated string padded to a multiple of 4.
    std::expected<std::string, std::string> str()
    {
        const auto start = at_;
        while (at_ < d_.size() && d_[at_] != 0)
            ++at_;
        if (at_ >= d_.size())
            return std::unexpected("unterminated string");
        std::string s(reinterpret_cast<const char *>(d_.data() + start), at_ - start);
        at_ = start + ((at_ - start) / 4 + 1) * 4;
        if (at_ > d_.size())
            return std::unexpected("truncated string padding");
        return s;
    }
    std::expected<Bytes, std::string> blob()
    {
        auto n = u32();
        if (!n)
            return std::unexpected(n.error());
        if (*n > left())
            return std::unexpected("truncated blob");
        Bytes b(d_.begin() + static_cast<std::ptrdiff_t>(at_),
                d_.begin() + static_cast<std::ptrdiff_t>(at_ + *n));
        at_ += (*n + 3u) / 4u * 4u;
        if (at_ > d_.size())
            return std::unexpected("truncated blob padding");
        return b;
    }
    std::span<const std::uint8_t> take(std::size_t n)
    {
        auto s = d_.subspan(at_, n);
        at_ += n;
        return s;
    }

private:
    std::span<const std::uint8_t> d_;
    std::size_t at_ = 0;
};

using Timed = std::vector<std::pair<std::optional<Timestamp>, Value>>;

std::expected<Value, std::string> read_arg(Reader &r, const std::string &tags, std::size_t &i);

std::expected<Value, std::string> read_arg(Reader &r, const std::string &tags, std::size_t &i)
{
    const char t = tags[i++];
    switch (t) {
    case 'i': {
        auto v = r.u32();
        if (!v)
            return std::unexpected(v.error());
        return Value::from(std::int64_t{static_cast<std::int32_t>(*v)});
    }
    case 'h': {
        auto v = r.u64();
        if (!v)
            return std::unexpected(v.error());
        return Value::from(static_cast<std::int64_t>(*v));
    }
    case 'f': {
        auto v = r.u32();
        if (!v)
            return std::unexpected(v.error());
        return Value::from(double{std::bit_cast<float>(*v)});
    }
    case 'd': {
        auto v = r.u64();
        if (!v)
            return std::unexpected(v.error());
        return Value::from(std::bit_cast<double>(*v));
    }
    case 's':
    case 'S': {
        auto s = r.str();
        if (!s)
            return std::unexpected(s.error());
        return Value::symbol(*s);
    }
    case 'b': {
        auto b = r.blob();
        if (!b)
            return std::unexpected(b.error());
        return Value::bytes(std::move(*b));
    }
    case 'T':
        return Value::from(true);
    case 'F':
        return Value::from(false);
    case 'N':
        return Value::bang();
    case 'I':
        return Value::from(std::numeric_limits<double>::infinity());
    case 'c': {
        auto v = r.u32();
        if (!v)
            return std::unexpected(v.error());
        const auto c = static_cast<char32_t>(*v);
        std::string s;
        // UTF-8 of one code point
        if (c < 0x80) {
            s.push_back(static_cast<char>(c));
        } else if (c < 0x800) {
            s.push_back(static_cast<char>(0xC0 | (c >> 6)));
            s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else if (c < 0x10000) {
            s.push_back(static_cast<char>(0xE0 | (c >> 12)));
            s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else if (c < 0x110000) {
            s.push_back(static_cast<char>(0xF0 | (c >> 18)));
            s.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else {
            return std::unexpected("invalid char");
        }
        return Value::symbol(s);
    }
    case 't': {
        auto v = r.u64();
        if (!v)
            return std::unexpected(v.error());
        return Value::from(static_cast<std::int64_t>(*v));
    }
    case 'm':
    case 'r': {
        if (r.left() < 4)
            return std::unexpected("truncated");
        const auto b = r.take(4);
        return Value::list({Value::from(int{b[0]}), Value::from(int{b[1]}), Value::from(int{b[2]}),
                            Value::from(int{b[3]})});
    }
    case '[': {
        std::vector<Value> items;
        while (i < tags.size() && tags[i] != ']') {
            auto v = read_arg(r, tags, i);
            if (!v)
                return v;
            items.push_back(std::move(*v));
        }
        if (i >= tags.size())
            return std::unexpected("unterminated array");
        ++i; // ']'
        return Value::list(std::move(items));
    }
    default:
        return std::unexpected(std::string("unknown type tag `") + t + "`");
    }
}

std::expected<Value, std::string> read_message(std::span<const std::uint8_t> d)
{
    Reader r(d);
    auto addr = r.str();
    if (!addr)
        return std::unexpected(addr.error());
    if (addr->empty() || (*addr)[0] != '/')
        return std::unexpected("address must start with `/`");
    std::vector<Value> items{Value::symbol(*addr)};
    if (r.done())
        return Value::list(std::move(items)); // no type tags: no arguments
    auto tags = r.str();
    if (!tags)
        return std::unexpected(tags.error());
    if (tags->empty() || (*tags)[0] != ',')
        return std::unexpected("type tags must start with `,`");
    std::size_t i = 1;
    while (i < tags->size()) {
        if ((*tags)[i] == ']')
            return std::unexpected("unbalanced `]`");
        auto v = read_arg(r, *tags, i);
        if (!v)
            return std::unexpected(v.error());
        items.push_back(std::move(*v));
    }
    return Value::list(std::move(items));
}

std::expected<void, std::string> read_packet(std::span<const std::uint8_t> d,
                                             std::optional<Timestamp> at, int depth, Timed &out)
{
    if (depth > max_depth)
        return std::unexpected("bundles nested too deep");
    static constexpr char bundle_tag[8] = {'#', 'b', 'u', 'n', 'd', 'l', 'e', '\0'};
    if (d.size() >= 8 && std::memcmp(d.data(), bundle_tag, 8) == 0) {
        Reader r(d.subspan(8));
        auto tt = r.u64();
        if (!tt)
            return std::unexpected(tt.error());
        const TimeTag tag{static_cast<std::uint32_t>(*tt >> 32),
                          static_cast<std::uint32_t>(*tt & 0xFFFFFFFFu)};
        const auto t = timetag_to_wall(tag);
        while (!r.done()) {
            auto n = r.u32();
            if (!n)
                return std::unexpected(n.error());
            if (*n > r.left() || *n % 4 != 0)
                return std::unexpected("bad bundle element size");
            if (auto ok = read_packet(r.take(*n), t ? t : at, depth + 1, out); !ok)
                return ok;
        }
        return {};
    }
    auto m = read_message(d);
    if (!m)
        return std::unexpected(m.error());
    out.emplace_back(at, std::move(*m));
    return {};
}

// ------------------------------------------------------------------------------------ writing

void put_u32(Bytes &out, std::uint32_t v)
{
    for (int s = 24; s >= 0; s -= 8)
        out.push_back(static_cast<std::uint8_t>(v >> s));
}

void put_u64(Bytes &out, std::uint64_t v)
{
    put_u32(out, static_cast<std::uint32_t>(v >> 32));
    put_u32(out, static_cast<std::uint32_t>(v));
}

void put_str(Bytes &out, std::string_view s)
{
    out.insert(out.end(), s.begin(), s.end());
    const std::size_t pad = 4 - s.size() % 4; // at least one NUL
    out.insert(out.end(), pad, 0);
}

std::expected<void, std::string> put_arg(const Value &v, std::string &tags, Bytes &data)
{
    if (const auto *i = v.get_if<std::int64_t>()) {
        if (*i >= INT32_MIN && *i <= INT32_MAX) {
            tags += 'i';
            put_u32(data, static_cast<std::uint32_t>(static_cast<std::int32_t>(*i)));
        } else {
            tags += 'h';
            put_u64(data, static_cast<std::uint64_t>(*i));
        }
    } else if (const auto *f = v.get_if<double>()) {
        tags += 'f';
        put_u32(data, std::bit_cast<std::uint32_t>(static_cast<float>(*f)));
    } else if (const auto *q = v.get_if<Quantity>()) {
        tags += 'f';
        put_u32(data, std::bit_cast<std::uint32_t>(static_cast<float>(q->value)));
    } else if (const auto *b = v.get_if<bool>()) {
        tags += *b ? 'T' : 'F';
    } else if (const auto *s = v.get_if<Symbol>()) {
        tags += 's';
        put_str(data, s->view());
    } else if (const auto *str = v.get_if<StringPtr>()) {
        tags += 's';
        put_str(data, *str ? std::string_view(**str) : std::string_view{});
    } else if (const auto *bytes = v.get_if<BytesPtr>()) {
        tags += 'b';
        const std::size_t n = *bytes ? (*bytes)->size() : 0;
        put_u32(data, static_cast<std::uint32_t>(n));
        if (n)
            data.insert(data.end(), (*bytes)->begin(), (*bytes)->end());
        data.insert(data.end(), (4 - n % 4) % 4, 0);
    } else if (v.get_if<Bang>()) {
        tags += 'N';
    } else if (const auto *l = v.get_if<ListPtr>()) {
        tags += '[';
        if (*l)
            for (const Value &x : **l)
                if (auto ok = put_arg(x, tags, data); !ok)
                    return ok;
        tags += ']';
    } else {
        return std::unexpected("cannot send " + std::string(v.type_name()) + " over OSC");
    }
    return {};
}

} // namespace

std::optional<Timestamp> timetag_to_wall(TimeTag t) noexcept
{
    if (t.seconds == 0 && t.fraction <= 1)
        return std::nullopt;
    const std::int64_t secs = std::int64_t{t.seconds} - ntp_to_unix;
    const std::int64_t nanos = (std::int64_t{t.fraction} * 1'000'000'000) >> 32;
    return Timestamp{secs * 1'000'000'000 + nanos};
}

TimeTag wall_to_timetag(Timestamp t) noexcept
{
    const std::int64_t ns = t.ns_since_epoch;
    const std::int64_t secs = ns / 1'000'000'000;
    const std::int64_t rem = ns % 1'000'000'000;
    return TimeTag{static_cast<std::uint32_t>(secs + ntp_to_unix),
                   static_cast<std::uint32_t>(((rem << 32) + 999'999'999) / 1'000'000'000)};
}

std::expected<std::vector<std::pair<std::optional<Timestamp>, Value>>, std::string>
decode_timed(std::span<const std::uint8_t> datagram)
{
    Timed out;
    if (auto ok = read_packet(datagram, std::nullopt, 0, out); !ok)
        return std::unexpected("bad OSC packet: " + ok.error());
    return out;
}

std::expected<std::vector<Value>, std::string> decode(std::span<const std::uint8_t> datagram)
{
    auto timed = decode_timed(datagram);
    if (!timed)
        return std::unexpected(timed.error());
    std::vector<Value> out;
    for (auto &[t, v] : *timed)
        out.push_back(std::move(v));
    return out;
}

std::expected<Bytes, std::string> encode(const Value &message)
{
    std::string addr;
    std::span<const Value> args;
    if (const auto *l = message.get_if<ListPtr>(); l && *l && !(*l)->empty()) {
        addr = to_string((**l)[0]);
        args = std::span(**l).subspan(1);
    } else if (const auto *s = message.get_if<Symbol>()) {
        addr = std::string(s->view());
    } else {
        return std::unexpected("expected `/address args…`, got `" + to_string(message) + "`");
    }
    if (!addr.starts_with('/'))
        return std::unexpected("OSC address must start with `/`, got `" + addr + "`");
    std::string tags = ",";
    Bytes data;
    for (const Value &a : args)
        if (auto ok = put_arg(a, tags, data); !ok)
            return std::unexpected(ok.error());
    Bytes out;
    put_str(out, addr);
    put_str(out, tags);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

Bytes encode_bundle(TimeTag t, std::span<const Bytes> elements)
{
    Bytes out;
    put_str(out, "#bundle");
    put_u32(out, t.seconds);
    put_u32(out, t.fraction);
    for (const Bytes &e : elements) {
        put_u32(out, static_cast<std::uint32_t>(e.size()));
        out.insert(out.end(), e.begin(), e.end());
    }
    return out;
}

} // namespace hy::io_osc
