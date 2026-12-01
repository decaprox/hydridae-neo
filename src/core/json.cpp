#include "hy/core/json.hpp"

#include <cstdint>
#include <limits>

#include "hy/core/number_format.hpp"
#include "json_internal.hpp"

namespace hy {
namespace {

using J = nlohmann::json;

constexpr int max_depth = 128; // serde_json's recursion limit

void newline(std::string &out, const JsonStyle &st, int depth)
{
    if (!st.pretty)
        return;
    out += '\n';
    out.append(static_cast<std::size_t>(depth) * 2, ' ');
}

std::expected<void, JsonError> write(const Value &v, std::string &out, const JsonStyle &st,
                                     int depth)
{
    switch (v.index()) {
    case 0:
        out += "null";
        return {};
    case 1:
        out += *v.get_if<bool>() ? "true" : "false";
        return {};
    case 2:
        out += std::to_string(*v.get_if<std::int64_t>());
        return {};
    case 3: {
        auto s = fmt_json(*v.get_if<double>());
        if (!s)
            return std::unexpected(
                JsonError{"value of type `non-finite float` cannot be stored in a patch"});
        out += *s;
        return {};
    }
    case 5:
        write_json_string(out, v.get_if<Symbol>()->view());
        return {};
    case 6:
        write_json_string(out, **v.get_if<StringPtr>());
        return {};
    case 7: {
        const auto &items = **v.get_if<ListPtr>();
        if (items.empty()) {
            out += "[]";
            return {};
        }
        out += '[';
        bool first = true;
        for (const Value &e : items) {
            if (!first)
                out += ',';
            first = false;
            newline(out, st, depth + 1);
            if (auto r = write(e, out, st, depth + 1); !r)
                return r;
        }
        newline(out, st, depth);
        out += ']';
        return {};
    }
    case 8: {
        const auto &items = **v.get_if<DictPtr>();
        if (items.empty()) {
            out += "{}";
            return {};
        }
        out += '{';
        bool first = true;
        for (const auto &[k, e] : items) {
            if (!first)
                out += ',';
            first = false;
            newline(out, st, depth + 1);
            write_json_string(out, k.view());
            out += st.pretty ? ": " : ":";
            if (auto r = write(e, out, st, depth + 1); !r)
                return r;
        }
        newline(out, st, depth);
        out += '}';
        return {};
    }
    default:
        return std::unexpected(JsonError{"value of type `" + std::string(v.type_name()) +
                                         "` cannot be stored in a patch"});
    }
}

} // namespace

std::expected<Value, JsonError> value_from_nlohmann(const J &j, int depth)
{
    if (depth > max_depth)
        return std::unexpected(JsonError{"recursion limit exceeded"});
    switch (j.type()) {
    case J::value_t::null:
        return Value::bang();
    case J::value_t::boolean:
        return Value::from(j.get<bool>());
    case J::value_t::number_integer:
        return Value::from(j.get<std::int64_t>());
    case J::value_t::number_unsigned: {
        const auto u = j.get<std::uint64_t>();
        if (u <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
            return Value::from(static_cast<std::int64_t>(u));
        return Value::from(static_cast<double>(u)); // beyond int64: Float, like Rust
    }
    case J::value_t::number_float: {
        const double d = j.get<double>();
        if (!std::isfinite(d))
            return std::unexpected(JsonError{"number out of range"});
        return Value::from(d);
    }
    case J::value_t::string:
        return Value::symbol(j.get_ref<const std::string &>());
    case J::value_t::array: {
        std::vector<Value> items;
        items.reserve(j.size());
        for (const J &e : j) {
            auto v = value_from_nlohmann(e, depth + 1);
            if (!v)
                return v;
            items.push_back(std::move(*v));
        }
        return Value::list(std::move(items));
    }
    case J::value_t::object: {
        std::map<Symbol, Value> items;
        for (auto it = j.begin(); it != j.end(); ++it) {
            auto v = value_from_nlohmann(it.value(), depth + 1);
            if (!v)
                return v;
            items.insert_or_assign(Symbol::intern(it.key()), std::move(*v));
        }
        return Value::dict(std::move(items));
    }
    default:
        return std::unexpected(JsonError{"unsupported JSON value"});
    }
}

std::expected<Value, JsonError> value_from_json_text(std::string_view text)
{
    J j;
    try {
        j = J::parse(text.begin(), text.end(), nullptr, /*allow_exceptions=*/true,
                     /*ignore_comments=*/false);
    } catch (const J::exception &e) {
        return std::unexpected(JsonError{e.what()});
    }
    return value_from_nlohmann(j, 0);
}

std::expected<void, JsonError> write_json(const Value &v, std::string &out, JsonStyle style)
{
    const std::size_t mark = out.size();
    auto r = write(v, out, style, style.depth);
    if (!r)
        out.resize(mark);
    return r;
}

std::expected<std::string, JsonError> value_to_json_text(const Value &v, JsonStyle style)
{
    std::string out;
    if (auto r = write_json(v, out, style); !r)
        return std::unexpected(std::move(r.error()));
    return out;
}

void write_json_string(std::string &out, std::string_view s)
{
    static constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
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
        default:
            if (c < 0x20) {
                out += "\\u00";
                out += hex[c >> 4];
                out += hex[c & 15];
            } else {
                out += ch;
            }
        }
    }
    out += '"';
}

} // namespace hy
