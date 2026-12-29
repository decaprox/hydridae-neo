#include "hy/core/text.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>

#include "utf8.hpp"

namespace hy {
namespace {

using detail::Cp;
using detail::decode_utf8;
using detail::is_space;

bool contains_space(std::string_view s)
{
    for (std::size_t i = 0; i < s.size();) {
        const Cp c = decode_utf8(s, i);
        if (is_space(c.cp))
            return true;
        i += c.len;
    }
    return false;
}

struct Token
{
    bool is_attr = false;
    std::string text; // attr name, or the word (atoms are parsed later)
    Value atom;       // set for atoms
};

std::expected<std::vector<Token>, TextError> tokenize(std::string_view s)
{
    std::vector<Token> out;
    std::size_t i = 0;
    while (i < s.size()) {
        const Cp c = decode_utf8(s, i);
        if (is_space(c.cp)) {
            i += c.len;
            continue;
        }
        if (c.cp == '"') {
            ++i;
            std::string buf;
            for (;;) {
                if (i >= s.size())
                    return std::unexpected(TextError{TextError::Kind::UnterminatedString});
                const char ch = s[i++];
                if (ch == '"')
                    break;
                if (ch == '\\') {
                    if (i >= s.size())
                        return std::unexpected(TextError{TextError::Kind::UnterminatedString});
                    const char e = s[i++];
                    buf += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                } else {
                    buf += ch;
                }
            }
            out.push_back({false, {}, Value::string(buf)});
            continue;
        }
        const std::size_t start = i;
        while (i < s.size()) {
            const Cp w = decode_utf8(s, i);
            if (is_space(w.cp))
                break;
            i += w.len;
        }
        const std::string_view word = s.substr(start, i - start);
        if (word.front() == '@') {
            if (word.size() == 1)
                return std::unexpected(TextError{TextError::Kind::EmptyAttr});
            out.push_back({true, std::string(word.substr(1)), {}});
        } else {
            out.push_back({false, {}, parse_atom(word)});
        }
    }
    return out;
}

bool all_digits(std::string_view s)
{
    if (s.empty())
        return false;
    for (const char c : s)
        if (c < '0' || c > '9')
            return false;
    return true;
}

std::optional<std::int64_t> parse_i64(std::string_view w)
{
    std::string_view digits = w;
    if (!digits.empty() && (digits[0] == '+' || digits[0] == '-'))
        digits.remove_prefix(1);
    if (!all_digits(digits))
        return std::nullopt;
    if (w[0] == '+')
        w.remove_prefix(1);
    std::int64_t v = 0;
    const auto r = std::from_chars(w.data(), w.data() + w.size(), v);
    if (r.ec != std::errc() || r.ptr != w.data() + w.size())
        return std::nullopt;
    return v;
}

/// Finite double for the whole word, like Rust `str::parse::<f64>` filtered by `is_finite`.
std::optional<double> parse_finite_f64(std::string_view w)
{
    if (w.empty())
        return std::nullopt;
    std::string_view body = w;
    if (body[0] == '+')
        body.remove_prefix(1);
    if (body.empty() || body[0] == '+') // from_chars takes '-' but never '+': no "+-1", "++1"
        return std::nullopt;
    if (w[0] == '+' && body[0] == '-')
        return std::nullopt;
    double v = 0;
    const auto r = std::from_chars(body.data(), body.data() + body.size(), v);
    if (r.ptr != body.data() + body.size() && r.ec != std::errc::result_out_of_range)
        return std::nullopt;
    if (r.ec == std::errc::result_out_of_range) {
        // Overflow is infinity in Rust (-> not finite -> Symbol); underflow is a signed zero.
        const std::size_t e = body.find_first_of("eE");
        if (e == std::string_view::npos || e + 1 >= body.size() || body[e + 1] != '-')
            return std::nullopt;
        if (!all_digits(body.substr(e + 2)))
            return std::nullopt;
        return body[0] == '-' ? -0.0 : 0.0;
    }
    if (r.ec != std::errc() || !std::isfinite(v))
        return std::nullopt;
    return v;
}

void format_atom(const Value &v, std::string &out)
{
    const auto quote = [&out](std::string_view s) {
        out += '"';
        for (const char c : s) {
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
            case '\t':
                out += "\\t";
                break;
            default:
                out += c;
            }
        }
        out += '"';
    };
    if (const auto *s = v.get_if<StringPtr>()) {
        quote(**s);
    } else if (const auto *sym = v.get_if<Symbol>();
               sym && (sym->empty() || contains_space(sym->view()))) {
        quote(sym->view());
    } else if (const auto *l = v.get_if<ListPtr>()) {
        bool first = true;
        for (const Value &e : **l) {
            if (!first)
                out += ' ';
            first = false;
            format_atom(e, out);
        }
    } else {
        out += to_string(v);
    }
}

} // namespace

std::string TextError::message() const
{
    switch (kind) {
    case Kind::Empty:
        return "empty node text";
    case Kind::UnterminatedString:
        return "unterminated string";
    case Kind::EmptyAttr:
        return "attribute name expected after `@`";
    }
    return {};
}

Value parse_atom(std::string_view word)
{
    if (const auto i = parse_i64(word))
        return Value::from(*i);
    if (!word.empty()) {
        const char c = word[0];
        if (((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.')) {
            if (const auto f = parse_finite_f64(word))
                return Value::from(*f);
        }
    }
    if (word == "true")
        return Value::from(true);
    if (word == "false")
        return Value::from(false);
    return Value::symbol(word);
}

std::expected<BoxText, TextError> parse_box(std::string_view text)
{
    auto toks = tokenize(text);
    if (!toks)
        return std::unexpected(toks.error());
    if (toks->empty() || toks->front().is_attr)
        return std::unexpected(TextError{TextError::Kind::Empty});

    BoxText box;
    box.ty = to_string(toks->front().atom);

    std::optional<std::pair<std::string, std::vector<Value>>> current;
    const auto finish = [&] {
        if (!current)
            return;
        auto &[name, vals] = *current;
        Value v = vals.empty()       ? Value::from(true)
                  : vals.size() == 1 ? std::move(vals[0])
                                     : Value::list(std::move(vals));
        box.attrs.insert_or_assign(std::move(name), std::move(v));
        current.reset();
    };
    for (std::size_t k = 1; k < toks->size(); ++k) {
        Token &t = (*toks)[k];
        if (t.is_attr) {
            finish();
            current.emplace(std::move(t.text), std::vector<Value>{});
        } else if (current) {
            current->second.push_back(std::move(t.atom));
        } else {
            box.args.push_back(std::move(t.atom));
        }
    }
    finish();
    return box;
}

std::string format_box(std::string_view ty, std::span<const Value> args, const Attrs &attrs)
{
    std::string out(ty);
    for (const Value &a : args) {
        out += ' ';
        format_atom(a, out);
    }
    for (const auto &[k, v] : attrs) {
        out += " @";
        out += k;
        if (!(v == Value::from(true))) {
            out += ' ';
            format_atom(v, out);
        }
    }
    return out;
}

std::optional<Symbol> arg_symbol(std::span<const Value> args, std::size_t i)
{
    if (i < args.size())
        if (const auto *s = args[i].get_if<Symbol>())
            return *s;
    return std::nullopt;
}

namespace {

const char *symbol_name(char c)
{
    switch (c) {
    case '+':
        return "plus";
    case '-':
        return "minus";
    case '*':
        return "times";
    case '/':
        return "div";
    case '%':
        return "mod";
    case '<':
        return "lt";
    case '>':
        return "gt";
    case '=':
        return "eq";
    case '!':
        return "not";
    case '&':
        return "and";
    case '|':
        return "or";
    case '^':
        return "xor";
    case '~':
        return "tilde";
    default:
        return "x";
    }
}

bool plain(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' ||
           c == '-' || c == '_';
}

} // namespace

std::string node_file_name(std::string_view node)
{
    if (std::ranges::all_of(node, plain))
        return std::string(node);
    if (std::ranges::all_of(node, [](char c) { return plain(c) || c == '/'; })) {
        std::string out;
        for (const char c : node)
            out += c == '/' ? std::string("__") : std::string(1, c);
        return out;
    }
    std::string out = "op_";
    bool first = true;
    for (const char c : node) {
        if (!first)
            out += '_';
        first = false;
        out += plain(c) ? std::string(1, c) : std::string(symbol_name(c));
    }
    return out;
}

} // namespace hy
