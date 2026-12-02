#include "hy/io_net/dns.hpp"

#include <cctype>

namespace hy::io_net::dns {

namespace {

void u16(Bytes &out, std::uint16_t v)
{
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}

void u32(Bytes &out, std::uint32_t v)
{
    u16(out, static_cast<std::uint16_t>(v >> 16));
    u16(out, static_cast<std::uint16_t>(v));
}

void name(Bytes &out, std::string_view n)
{
    while (!n.empty() && n != ".") {
        const auto dot = n.find('.');
        const std::string_view label = n.substr(0, dot);
        out.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(label.size(), 63)));
        out.insert(out.end(), label.begin(),
                   label.begin() +
                       static_cast<std::ptrdiff_t>(std::min<std::size_t>(label.size(), 63)));
        if (dot == std::string_view::npos)
            break;
        n.remove_prefix(dot + 1);
    }
    out.push_back(0);
}

class Reader
{
public:
    explicit Reader(std::span<const std::uint8_t> d)
        : d_(d)
    {}
    bool has(std::size_t n) const { return at_ + n <= d_.size(); }
    std::uint16_t u16()
    {
        const auto v = static_cast<std::uint16_t>((d_[at_] << 8) | d_[at_ + 1]);
        at_ += 2;
        return v;
    }
    std::uint32_t u32()
    {
        const std::uint32_t hi = u16();
        return (hi << 16) | u16();
    }
    std::expected<std::string, std::string> name() { return name_at(at_, true, 0); }
    std::size_t at() const { return at_; }
    void skip(std::size_t n) { at_ += n; }
    std::span<const std::uint8_t> data() const { return d_; }

private:
    std::expected<std::string, std::string> name_at(std::size_t &pos, bool advance, int jumps)
    {
        if (jumps > 16)
            return std::unexpected("name compression loop");
        std::string out;
        std::size_t p = pos;
        while (true) {
            if (p >= d_.size())
                return std::unexpected("truncated name");
            const std::uint8_t len = d_[p];
            if ((len & 0xC0) == 0xC0) {
                if (p + 1 >= d_.size())
                    return std::unexpected("truncated pointer");
                std::size_t target = ((len & 0x3Fu) << 8) | d_[p + 1];
                if (target >= p)
                    return std::unexpected("forward name pointer");
                auto rest = name_at(target, false, jumps + 1);
                if (!rest)
                    return rest;
                out += *rest;
                p += 2;
                break;
            }
            ++p;
            if (len == 0) {
                if (out.empty())
                    out = ".";
                break;
            }
            if (p + len > d_.size())
                return std::unexpected("truncated label");
            out.append(reinterpret_cast<const char *>(d_.data() + p), len);
            out += '.';
            p += len;
        }
        if (advance)
            pos = p;
        return out;
    }

    std::span<const std::uint8_t> d_;
    std::size_t at_ = 0;
};

} // namespace

Bytes encode(const Message &m)
{
    Bytes out;
    u16(out, 0);                            // id
    u16(out, m.response ? 0x8400 : 0x0000); // QR + AA for answers
    u16(out, static_cast<std::uint16_t>(m.questions.size()));
    u16(out, static_cast<std::uint16_t>(m.records.size()));
    u16(out, 0);
    u16(out, 0);
    for (const Question &q : m.questions) {
        name(out, q.name);
        u16(out, q.type);
        u16(out, 1); // IN
    }
    for (const Record &r : m.records) {
        name(out, r.name);
        u16(out, r.type);
        // cache-flush for unique records (SRV, TXT, A), not for the shared PTR
        u16(out, static_cast<std::uint16_t>(r.type == PTR ? 1 : 0x8001));
        u32(out, r.ttl);
        Bytes rdata;
        switch (r.type) {
        case PTR:
            name(rdata, r.target);
            break;
        case SRV:
            u16(rdata, 0);
            u16(rdata, 0);
            u16(rdata, r.port);
            name(rdata, r.target);
            break;
        case TXT:
            for (const std::string &t : r.txt) {
                rdata.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(t.size(), 255)));
                rdata.insert(rdata.end(), t.begin(),
                             t.begin() +
                                 static_cast<std::ptrdiff_t>(std::min<std::size_t>(t.size(), 255)));
            }
            if (r.txt.empty())
                rdata.push_back(0);
            break;
        case A:
            rdata.insert(rdata.end(), r.a.begin(), r.a.end());
            break;
        default:
            break;
        }
        u16(out, static_cast<std::uint16_t>(rdata.size()));
        out.insert(out.end(), rdata.begin(), rdata.end());
    }
    return out;
}

std::expected<Message, std::string> decode(std::span<const std::uint8_t> data)
{
    Reader r(data);
    if (!r.has(12))
        return std::unexpected("truncated header");
    r.u16(); // id
    const std::uint16_t flags = r.u16();
    const std::uint16_t qd = r.u16(), an = r.u16(), ns = r.u16(), ar = r.u16();
    Message m;
    m.response = flags & 0x8000;
    for (int i = 0; i < qd; ++i) {
        auto n = r.name();
        if (!n)
            return std::unexpected(n.error());
        if (!r.has(4))
            return std::unexpected("truncated question");
        Question q{*n, r.u16()};
        r.u16(); // class
        m.questions.push_back(std::move(q));
    }
    for (int i = 0; i < an + ns + ar; ++i) {
        auto n = r.name();
        if (!n)
            return std::unexpected(n.error());
        if (!r.has(10))
            return std::unexpected("truncated record");
        Record rec;
        rec.name = *n;
        rec.type = r.u16();
        r.u16(); // class
        rec.ttl = r.u32();
        const std::uint16_t len = r.u16();
        if (!r.has(len))
            return std::unexpected("truncated record data");
        const std::size_t start = r.at();
        switch (rec.type) {
        case PTR: {
            auto t = r.name();
            if (!t)
                return std::unexpected(t.error());
            rec.target = *t;
            break;
        }
        case SRV: {
            if (len < 7)
                return std::unexpected("short SRV");
            r.u16();
            r.u16();
            rec.port = r.u16();
            auto t = r.name();
            if (!t)
                return std::unexpected(t.error());
            rec.target = *t;
            break;
        }
        case TXT: {
            std::size_t p = start;
            while (p < start + len) {
                const std::size_t l = data[p++];
                if (p + l > start + len)
                    return std::unexpected("truncated TXT");
                if (l)
                    rec.txt.emplace_back(reinterpret_cast<const char *>(data.data() + p), l);
                p += l;
            }
            break;
        }
        case A:
            if (len != 4)
                return std::unexpected("bad A record");
            for (std::size_t k = 0; k < 4; ++k)
                rec.a[k] = data[start + k];
            break;
        default:
            break;
        }
        // continue after the data whatever the reader consumed inside it
        if (r.at() > start + len)
            return std::unexpected("record data overrun");
        r.skip(start + len - r.at());
        m.records.push_back(std::move(rec));
    }
    return m;
}

bool same_name(std::string_view a, std::string_view b) noexcept
{
    const auto strip = [](std::string_view s) {
        if (!s.empty() && s.back() == '.')
            s.remove_suffix(1);
        return s;
    };
    a = strip(a);
    b = strip(b);
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

std::string service_type(std::string_view s)
{
    while (!s.empty() && s.back() == '.')
        s.remove_suffix(1);
    if (s.ends_with(".local"))
        return std::string(s) + ".";
    return std::string(s) + ".local.";
}

} // namespace hy::io_net::dns
