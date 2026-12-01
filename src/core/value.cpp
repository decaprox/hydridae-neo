#include "hy/core/value.hpp"

#include <cmath>
#include <limits>
#include <type_traits>

#include "hy/core/number_format.hpp"

namespace hy {
namespace {

template <class T>
struct is_shared_ptr : std::false_type
{};
template <class T>
struct is_shared_ptr<std::shared_ptr<T>> : std::true_type
{};

// Deep comparison of two shared pointers (the same pointer means equal).
template <class T>
bool ptr_eq(const std::shared_ptr<const T> &a, const std::shared_ptr<const T> &b)
{
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    return *a == *b;
}

} // namespace

bool operator==(const Digital &a, const Digital &b)
{
    if (a.t0 != b.t0 || a.samplerate != b.samplerate || a.channels != b.channels ||
        a.unit_size != b.unit_size || !ptr_eq(a.data, b.data)) {
        return false;
    }
    if (a.annotations.has_value() != b.annotations.has_value())
        return false;
    return !a.annotations || ptr_eq(*a.annotations, *b.annotations);
}

bool operator==(const Image &a, const Image &b)
{
    return a.width == b.width && a.height == b.height && a.stride == b.stride &&
           a.format == b.format && a.timestamp == b.timestamp && a.frame == b.frame &&
           ptr_eq(a.data, b.data);
}

bool Digital::bit(std::size_t i, std::size_t c) const noexcept
{
    if (!data)
        return false;
    const std::size_t us = std::max<std::size_t>(unit_size, 1);
    const std::size_t pos = i * us + c / 8;
    if (i >= sample_count() || c / 8 >= us)
        return false;
    return ((*data)[pos] >> (c % 8)) & 1;
}

std::string_view pixel_format_name(PixelFormat f) noexcept
{
    switch (f) {
    case PixelFormat::Gray8:
        return "Gray8";
    case PixelFormat::Gray16:
        return "Gray16";
    case PixelFormat::Rgb8:
        return "Rgb8";
    case PixelFormat::Bgr8:
        return "Bgr8";
    case PixelFormat::Rgba8:
        return "Rgba8";
    case PixelFormat::F32:
        return "F32";
    }
    return "?";
}

bool operator==(const Value &a, const Value &b)
{
    if (a.v_.index() != b.v_.index())
        return false;
    return std::visit(
        [&b](const auto &x) {
            using T = std::decay_t<decltype(x)>;
            const T &y = *std::get_if<T>(&b.v_);
            if constexpr (is_shared_ptr<T>::value) {
                return ptr_eq(x, y);
            } else {
                return x == y;
            }
        },
        a.v_);
}

Value Value::string(std::string_view s)
{
    return Value(Variant(std::in_place_index<6>, std::make_shared<const std::string>(s)));
}
Value Value::list(std::vector<Value> items)
{
    return Value(Variant(std::in_place_index<7>,
                         std::make_shared<const std::vector<Value>>(std::move(items))));
}
Value Value::dict(std::map<Symbol, Value> items)
{
    return Value(Variant(std::in_place_index<8>,
                         std::make_shared<const std::map<Symbol, Value>>(std::move(items))));
}
Value Value::waveform(Waveform w)
{
    return Value(Variant(std::in_place_index<10>, std::make_shared<const Waveform>(std::move(w))));
}
Value Value::digital(Digital d)
{
    return Value(Variant(std::in_place_index<11>, std::make_shared<const Digital>(std::move(d))));
}
Value Value::image(Image i)
{
    return Value(Variant(std::in_place_index<12>, std::make_shared<const Image>(std::move(i))));
}
Value Value::bytes(std::vector<std::uint8_t> b)
{
    return Value(Variant(std::in_place_index<13>,
                         std::make_shared<const std::vector<std::uint8_t>>(std::move(b))));
}
Value Value::error(std::string_view message, std::optional<Symbol> source)
{
    return Value(Variant(std::in_place_index<15>, std::make_shared<const ErrorValue>(
                                                      ErrorValue{std::string(message), source})));
}

Value Value::rest_of(std::span<const Value> items)
{
    if (items.empty())
        return Value();
    if (items.size() == 1)
        return items[0];
    return list(std::vector<Value>(items.begin(), items.end()));
}

std::string_view Value::type_name() const noexcept
{
    static constexpr std::string_view names[] = {
        "bang", "bool",  "int",      "float",   "quantity", "symbol", "string",    "list",
        "dict", "array", "waveform", "digital", "image",    "bytes",  "timestamp", "error"};
    return names[v_.index()];
}

std::optional<double> Value::as_f64() const noexcept
{
    switch (v_.index()) {
    case 1:
        return std::get<1>(v_) ? 1.0 : 0.0;
    case 2:
        return static_cast<double>(std::get<2>(v_));
    case 3:
        return std::get<3>(v_);
    case 4:
        return std::get<4>(v_).value;
    default:
        return std::nullopt;
    }
}

std::optional<std::int64_t> Value::as_i64() const noexcept
{
    switch (v_.index()) {
    case 1:
        return std::get<1>(v_) ? 1 : 0;
    case 2:
        return std::get<2>(v_);
    default:
        return std::nullopt; // Float is not converted
    }
}

std::int64_t Value::to_i64_lossy() const noexcept
{
    double d;
    if (v_.index() == 3) {
        d = std::get<3>(v_);
    } else if (v_.index() == 4) {
        d = std::get<4>(v_).value;
    } else {
        return as_i64().value_or(0);
    }
    // Like `as i64` in Rust: truncate toward zero, saturate, NaN -> 0.
    if (std::isnan(d))
        return 0;
    if (d >= 9223372036854775808.0)
        return std::numeric_limits<std::int64_t>::max();
    if (d <= -9223372036854775808.0)
        return std::numeric_limits<std::int64_t>::min();
    return static_cast<std::int64_t>(d);
}

bool Value::is_number() const noexcept
{
    const auto i = v_.index();
    return i >= 1 && i <= 4;
}

bool Value::is_truthy() const noexcept
{
    switch (v_.index()) {
    case 0:
        return true;
    case 5:
        return !std::get<5>(v_).empty();
    case 6:
        return !std::get<6>(v_)->empty();
    case 7:
        return !std::get<7>(v_)->empty();
    default:
        return as_f64().value_or(0.0) != 0.0;
    }
}

bool loose_eq(const Value &a, const Value &b)
{
    if (a.is_number() && b.is_number())
        return *a.as_f64() == *b.as_f64();
    const auto sa = a.get_if<Symbol>();
    const auto sb = b.get_if<Symbol>();
    const auto ta = a.get_if<StringPtr>();
    const auto tb = b.get_if<StringPtr>();
    if (sa && tb)
        return sa->view() == **tb;
    if (ta && sb)
        return **ta == sb->view();
    return a == b;
}

// ---- to_string -------------------------------------------------------------------------------

namespace {

// Approximation of Rust's `char::is_printable` / grapheme-extend check used by `{:?}` for str.
// Exact for ASCII and Latin-1; for the rest it escapes controls, format characters, line/paragraph
// separators, private use, noncharacters and the combining diacritical marks block.
bool needs_unicode_escape(char32_t c)
{
    if (c < 0x20 || c == 0x7f)
        return true;
    if (c < 0xa0)
        return c >= 0x7f; // C1 controls
    if (c == 0xad)
        return true;
    if (c >= 0x300 && c <= 0x36f)
        return true;
    if (c >= 0x200b && c <= 0x200f)
        return true;
    if (c >= 0x2028 && c <= 0x202e)
        return true;
    if (c >= 0x2060 && c <= 0x206f)
        return true;
    if (c >= 0xe000 && c <= 0xf8ff)
        return true;
    if (c == 0xfeff || (c >= 0xfff0 && c <= 0xfffb) || c == 0xfffe || c == 0xffff)
        return true;
    if (c >= 0xf0000)
        return true;
    return false;
}

void append_debug_string(std::string &out, std::string_view s)
{
    static constexpr char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (std::size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        std::size_t len = 1;
        char32_t c = b;
        if (b >= 0xf0) {
            len = 4;
            c = b & 0x07;
        } else if (b >= 0xe0) {
            len = 3;
            c = b & 0x0f;
        } else if (b >= 0xc0) {
            len = 2;
            c = b & 0x1f;
        } else if (b >= 0x80) {
            c = 0xfffd;
        } // stray continuation byte
        if (len > 1) {
            if (i + len > s.size()) {
                c = 0xfffd;
                len = 1;
            } else {
                for (std::size_t k = 1; k < len; ++k)
                    c = (c << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
            }
        }
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        case 0:
            out += "\\0";
            break;
        default:
            if (needs_unicode_escape(c)) {
                out += "\\u{";
                bool started = false;
                for (int sh = 20; sh >= 0; sh -= 4) {
                    const unsigned d = (c >> sh) & 0xf;
                    if (d != 0 || started || sh == 0) {
                        out.push_back(hex[d]);
                        started = true;
                    }
                }
                out.push_back('}');
            } else {
                out.append(s.substr(i, len));
            }
        }
        i += len;
    }
    out.push_back('"');
}

void append_value(std::string &out, const Value &v);

void append_array(std::string &out, const Array &a)
{
    if (a.size() > 16) {
        out += "<array " + std::to_string(a.size()) + ">";
        return;
    }
    out.push_back('[');
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (i > 0)
            out.push_back(' ');
        switch (a.kind()) {
        case Array::Kind::I64:
            out += std::to_string(std::get<2>(a.data())[i]);
            break;
        case Array::Kind::U8:
            out += std::to_string(std::get<3>(a.data())[i]);
            break;
        case Array::Kind::Bool:
            out += std::get<4>(a.data()).v[i] != 0 ? "true" : "false";
            break;
        default:
            out += fmt_debug(*a.get_f64(i));
            break; // F32 widens to double first
        }
    }
    out.push_back(']');
}

void append_value(std::string &out, const Value &v)
{
    switch (v.index()) {
    case 0:
        out += "bang";
        break;
    case 1:
        out += std::get<1>(v.variant()) ? "true" : "false";
        break;
    case 2:
        out += std::to_string(std::get<2>(v.variant()));
        break;
    case 3:
        out += fmt_debug(std::get<3>(v.variant()));
        break;
    case 4: {
        const auto &q = std::get<4>(v.variant());
        out += fmt_debug(q.value);
        out.push_back(' ');
        out += q.unit.view();
        break;
    }
    case 5:
        out += std::get<5>(v.variant()).view();
        break;
    case 6:
        append_debug_string(out, *std::get<6>(v.variant()));
        break;
    case 7: {
        bool first = true;
        for (const Value &item : *std::get<7>(v.variant())) {
            if (!first)
                out.push_back(' ');
            first = false;
            if (item.index() == 7) {
                out.push_back('[');
                append_value(out, item);
                out.push_back(']');
            } else {
                append_value(out, item);
            }
        }
        break;
    }
    case 8: {
        out.push_back('{');
        bool first = true;
        for (const auto &[k, item] : *std::get<8>(v.variant())) {
            if (!first)
                out += ", ";
            first = false;
            out += k.view();
            out += ": ";
            append_value(out, item);
        }
        out.push_back('}');
        break;
    }
    case 9:
        append_array(out, std::get<9>(v.variant()));
        break;
    case 10: {
        const auto &w = *std::get<10>(v.variant());
        out +=
            "<waveform " + std::to_string(w.samples.size()) + " @ dt=" + fmt_display(w.dt) + "s>";
        break;
    }
    case 11: {
        const auto &d = *std::get<11>(v.variant());
        out += "<digital " + std::to_string(d.channels.size()) + " ch \xC3\x97 " +
               std::to_string(d.sample_count()) + " samples>";
        break;
    }
    case 12: {
        const auto &i = *std::get<12>(v.variant());
        out += "<image " + std::to_string(i.width) + "x" + std::to_string(i.height) + " ";
        out += pixel_format_name(i.format);
        out.push_back('>');
        break;
    }
    case 13:
        out += "<bytes " + std::to_string(std::get<13>(v.variant())->size()) + ">";
        break;
    case 14:
        out += "<time " + std::to_string(std::get<14>(v.variant()).ns_since_epoch) + ">";
        break;
    case 15:
        out += "<error: " + std::get<15>(v.variant())->message + ">";
        break;
    }
}

} // namespace

std::string to_string(const Value &v)
{
    std::string out;
    append_value(out, v);
    return out;
}

} // namespace hy
