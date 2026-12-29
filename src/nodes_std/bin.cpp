// Binary structures: `unpack.bin <format>`, `pack.bin <format>` (a Python `struct` subset;
// rust:crates/hy-nodes-std/src/bin.rs).
//
// Format: an optional byte order `<` (little, default), `>` or `!` (big), then codes with optional
// counts: `b B` 8-bit, `h H` 16, `i I` 32, `q Q` 64 (signed/unsigned), `f` f32, `d` f64, `?` bool,
// `x` a pad byte. Example: `<HHf` = two u16 and an f32, 8 bytes.
#include <bit>
#include <cstring>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

enum class Code { I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, Bool, Pad };

std::size_t code_size(Code c)
{
    switch (c) {
    case Code::I8:
    case Code::U8:
    case Code::Bool:
    case Code::Pad:
        return 1;
    case Code::I16:
    case Code::U16:
        return 2;
    case Code::I32:
    case Code::U32:
    case Code::F32:
        return 4;
    case Code::I64:
    case Code::U64:
    case Code::F64:
        return 8;
    }
    return 1;
}

/// A parsed format.
struct Format
{
    bool big = false;
    std::vector<Code> codes;

    static std::expected<Format, std::string> parse(std::string_view s)
    {
        Format f;
        std::size_t i = 0;
        if (!s.empty() && s[0] == '<')
            i = 1;
        else if (!s.empty() && (s[0] == '>' || s[0] == '!')) {
            f.big = true;
            i = 1;
        }
        std::string count;
        for (; i < s.size(); ++i) {
            const char c = s[i];
            if (c >= '0' && c <= '9') {
                count += c;
                continue;
            }
            Code code;
            switch (c) {
            case 'b':
                code = Code::I8;
                break;
            case 'B':
                code = Code::U8;
                break;
            case 'h':
                code = Code::I16;
                break;
            case 'H':
                code = Code::U16;
                break;
            case 'i':
            case 'l':
                code = Code::I32;
                break;
            case 'I':
            case 'L':
                code = Code::U32;
                break;
            case 'q':
                code = Code::I64;
                break;
            case 'Q':
                code = Code::U64;
                break;
            case 'f':
                code = Code::F32;
                break;
            case 'd':
                code = Code::F64;
                break;
            case '?':
                code = Code::Bool;
                break;
            case 'x':
                code = Code::Pad;
                break;
            case ' ':
                continue;
            default:
                return std::unexpected("unknown format code `" + std::string(1, c) + "`");
            }
            std::size_t n = 1;
            if (!count.empty()) {
                if (count.size() > 7) // a count this large would only exhaust the memory
                    return std::unexpected("number too large to fit in target type");
                n = std::stoul(count);
                if (n > (1u << 20))
                    return std::unexpected("repeat count too large");
            }
            count.clear();
            f.codes.insert(f.codes.end(), n, code);
        }
        if (!count.empty())
            return std::unexpected("count without a code at the end of the format");
        return f;
    }

    std::size_t size() const
    {
        std::size_t n = 0;
        for (const Code c : codes)
            n += code_size(c);
        return n;
    }
    /// Number of values (pad bytes excluded).
    std::size_t values() const
    {
        return static_cast<std::size_t>(
            std::ranges::count_if(codes, [](Code c) { return c != Code::Pad; }));
    }

    template <class T>
    T load(const std::uint8_t *b) const
    {
        std::uint8_t tmp[sizeof(T)];
        std::memcpy(tmp, b, sizeof(T));
        if (big != (std::endian::native == std::endian::big))
            std::reverse(tmp, tmp + sizeof(T));
        T v;
        std::memcpy(&v, tmp, sizeof(T));
        return v;
    }
    template <class T>
    void store(std::vector<std::uint8_t> &out, T v) const
    {
        std::uint8_t tmp[sizeof(T)];
        std::memcpy(tmp, &v, sizeof(T));
        if (big != (std::endian::native == std::endian::big))
            std::reverse(tmp, tmp + sizeof(T));
        out.insert(out.end(), tmp, tmp + sizeof(T));
    }

    std::expected<std::vector<Value>, std::string> unpack(std::span<const std::uint8_t> data) const
    {
        if (data.size() != size())
            return std::unexpected("expected " + std::to_string(size()) + " bytes, got " +
                                   std::to_string(data.size()));
        std::vector<Value> out;
        std::size_t pos = 0;
        for (const Code c : codes) {
            const std::uint8_t *b = data.data() + pos;
            pos += code_size(c);
            switch (c) {
            case Code::Pad:
                break;
            case Code::Bool:
                out.push_back(Value::from(b[0] != 0));
                break;
            case Code::I8:
                out.push_back(Value::from(static_cast<std::int64_t>(load<std::int8_t>(b))));
                break;
            case Code::U8:
                out.push_back(Value::from(static_cast<std::int64_t>(load<std::uint8_t>(b))));
                break;
            case Code::I16:
                out.push_back(Value::from(static_cast<std::int64_t>(load<std::int16_t>(b))));
                break;
            case Code::U16:
                out.push_back(Value::from(static_cast<std::int64_t>(load<std::uint16_t>(b))));
                break;
            case Code::I32:
                out.push_back(Value::from(static_cast<std::int64_t>(load<std::int32_t>(b))));
                break;
            case Code::U32:
                out.push_back(Value::from(static_cast<std::int64_t>(load<std::uint32_t>(b))));
                break;
            case Code::I64:
                out.push_back(Value::from(load<std::int64_t>(b)));
                break;
            case Code::U64:
                out.push_back(Value::from(static_cast<std::int64_t>(load<std::uint64_t>(b))));
                break;
            case Code::F32:
                out.push_back(Value::from(static_cast<double>(load<float>(b))));
                break;
            case Code::F64:
                out.push_back(Value::from(load<double>(b)));
                break;
            }
        }
        return out;
    }

    std::expected<std::vector<std::uint8_t>, std::string> pack(std::span<const Value> values_) const
    {
        if (values_.size() != values())
            return std::unexpected("format needs " + std::to_string(values()) + " values, got " +
                                   std::to_string(values_.size()));
        std::vector<std::uint8_t> out;
        out.reserve(size());
        std::size_t next = 0;
        for (const Code c : codes) {
            if (c == Code::Pad) {
                out.push_back(0);
                continue;
            }
            const Value &v = values_[next++];
            const auto number_expected = [&v] {
                return std::unexpected("number expected, got " + quoted(v));
            };
            if (c == Code::Bool) {
                out.push_back(v.is_truthy() ? 1 : 0);
                continue;
            }
            if (c == Code::F32 || c == Code::F64) {
                const auto x = v.as_f64();
                if (!x)
                    return number_expected();
                if (c == Code::F32)
                    store(out, static_cast<float>(*x));
                else
                    store(out, *x);
                continue;
            }
            const auto i = to_i64(v);
            if (!i)
                return number_expected();
            const auto fits = [&](std::int64_t lo, std::int64_t hi,
                                  const char *what) -> std::optional<std::string> {
                if (*i < lo || *i > hi)
                    return std::to_string(*i) + " does not fit " + what;
                return std::nullopt;
            };
            std::optional<std::string> bad;
            switch (c) {
            case Code::I8:
                (bad = fits(INT8_MIN, INT8_MAX, "i8")) ||
                    (store(out, static_cast<std::int8_t>(*i)), false);
                break;
            case Code::U8:
                (bad = fits(0, UINT8_MAX, "u8")) ||
                    (store(out, static_cast<std::uint8_t>(*i)), false);
                break;
            case Code::I16:
                (bad = fits(INT16_MIN, INT16_MAX, "i16")) ||
                    (store(out, static_cast<std::int16_t>(*i)), false);
                break;
            case Code::U16:
                (bad = fits(0, UINT16_MAX, "u16")) ||
                    (store(out, static_cast<std::uint16_t>(*i)), false);
                break;
            case Code::I32:
                (bad = fits(INT32_MIN, INT32_MAX, "i32")) ||
                    (store(out, static_cast<std::int32_t>(*i)), false);
                break;
            case Code::U32:
                (bad = fits(0, UINT32_MAX, "u32")) ||
                    (store(out, static_cast<std::uint32_t>(*i)), false);
                break;
            case Code::I64:
                store(out, *i);
                break;
            case Code::U64:
                store(out, static_cast<std::uint64_t>(*i));
                break;
            default:
                break;
            }
            if (bad)
                return std::unexpected(*bad);
        }
        return out;
    }
};

std::optional<std::vector<std::uint8_t>> bytes_of(const Value &v)
{
    if (const auto *b = v.get_if<BytesPtr>())
        return **b;
    if (const auto *l = v.get_if<ListPtr>()) {
        std::vector<std::uint8_t> out;
        for (const Value &x : **l) {
            const auto i = x.as_i64();
            if (!i || *i < 0 || *i > 255)
                return std::nullopt;
            out.push_back(static_cast<std::uint8_t>(*i));
        }
        return out;
    }
    if (const auto *s = v.get_if<StringPtr>())
        return std::vector<std::uint8_t>((*s)->begin(), (*s)->end());
    return std::nullopt;
}

class UnpackBin final : public Node
{
public:
    explicit UnpackBin(Format f)
        : fmt_(std::move(f))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        const auto b = bytes_of(value);
        if (!b) {
            ctx.error("expected bytes, got " + std::string(value.type_name()));
            return;
        }
        if (auto vals = fmt_.unpack(*b)) {
            ctx.clear_error();
            ctx.emit(0, Value::list(std::move(*vals)));
        } else {
            ctx.error(vals.error());
        }
    }

private:
    Format fmt_;
};

class PackBin final : public Node
{
public:
    explicit PackBin(Format f)
        : fmt_(std::move(f))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        std::vector<Value> vals;
        if (const auto *l = value.get_if<ListPtr>())
            vals = **l;
        else
            vals = {std::move(value)};
        if (auto b = fmt_.pack(vals)) {
            ctx.clear_error();
            ctx.emit(0, Value::bytes(std::move(*b)));
        } else {
            ctx.error(b.error());
        }
    }

private:
    Format fmt_;
};

std::expected<Format, std::string> fmt_arg(std::span<const Value> args)
{
    if (args.empty())
        return std::unexpected("format expected, e.g. <HHf");
    return Format::parse(to_string(args[0]));
}

} // namespace

void register_bin(Registry &r)
{
    r.add(NodeDoc("unpack.bin", "flow",
                  "Decodes binary data (bytes or a list of byte values) with a struct format like "
                  "`<HHf` into a list.")
              .with_args("<format>"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              auto f = fmt_arg(args);
              if (!f)
                  return std::unexpected(f.error());
              return Instance::make<UnpackBin>(
                  Ports()
                      .hot("bytes", PortType::Any, "binary data")
                      .outlet("values", PortType::List, "list of numbers"),
                  std::move(*f));
          });
    r.add(NodeDoc("pack.bin", "flow",
                  "Encodes a list of numbers into bytes with a struct format like `>Bhf`.")
              .with_args("<format>"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              auto f = fmt_arg(args);
              if (!f)
                  return std::unexpected(f.error());
              return Instance::make<PackBin>(Ports()
                                                 .hot("values", PortType::Any, "list of numbers")
                                                 .outlet("bytes", PortType::Bytes, "binary data"),
                                             std::move(*f));
          });
}

} // namespace hy::nodes_std
