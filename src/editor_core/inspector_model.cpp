#include "hy/editor_core/inspector_model.hpp"

#include <algorithm>
#include <sstream>

#include "hy/core/text.hpp"

namespace hy::editor {

Value parse_value(const std::string &text)
{
    std::istringstream in(text);
    std::vector<std::string> words;
    for (std::string w; in >> w;)
        words.push_back(w);
    if (words.empty())
        return Value::bang();
    const auto first = text.find_first_not_of(" \t");
    const auto last = text.find_last_not_of(" \t");
    if (last > first && text[first] == '"' && text[last] == '"')
        return Value::string(text.substr(first + 1, last - first - 1));
    if (words.size() == 1)
        return parse_atom(words[0]);
    std::vector<Value> items;
    for (const auto &w : words)
        items.push_back(parse_atom(w));
    return Value::list(std::move(items));
}

namespace {
bool name_char(char c, bool first) noexcept
{
    const bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    return first ? alpha : alpha || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

std::string trimmed(std::string s)
{
    const auto a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

/// `line|slip|cobs|raw` -> its parts; empty without a bar.
std::vector<std::string> alternatives(const std::string &s)
{
    std::vector<std::string> out;
    if (s.find('|') == std::string::npos)
        return out;
    for (std::size_t a = 0;;) {
        const auto bar = s.find('|', a);
        if (auto part = trimmed(s.substr(a, bar - a)); !part.empty())
            out.push_back(std::move(part));
        if (bar == std::string::npos)
            break;
        a = bar + 1;
    }
    return out;
}

bool is_list_marker(const std::string &s)
{
    return s.find("...") != std::string::npos || s.find("\xe2\x80\xa6") != std::string::npos;
}

struct DocAttr
{
    std::string name, dflt;
    std::vector<std::string> options;
};

/// Every `@name` of `text`, with what follows it inside the same `[...]` (the default, or the
/// alternatives `a|b|c`).
void scan_attrs(const std::string &text, bool in_syntax, std::vector<DocAttr> &out)
{
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '@' || i + 1 >= text.size() || !name_char(text[i + 1], true))
            continue;
        if (i > 0 && name_char(text[i - 1], false))
            continue; // an e-mail address or similar
        std::size_t j = i + 1;
        while (j < text.size() && name_char(text[j], false))
            ++j;
        std::string name = text.substr(i + 1, j - i - 1);
        while (!name.empty() && (name.back() == '.' || name.back() == '-'))
            name.pop_back(); // the end of a sentence
        std::string dflt;
        std::vector<std::string> options;
        if (in_syntax) {
            const auto close = text.find_first_of("]>", j);
            const auto open = text.rfind('[', i);
            if (close != std::string::npos && open != std::string::npos &&
                text.find(']', open) >= i) {
                dflt = trimmed(text.substr(j, close - j));
                if (dflt.find('@') == std::string::npos)
                    options = alternatives(dflt);
                if (dflt.find('@') != std::string::npos || !options.empty() || is_list_marker(dflt))
                    dflt.clear(); // a choice or a list: no single default
            }
        }
        if (name.empty() ||
            std::ranges::any_of(out, [&](const DocAttr &p) { return p.name == name; }))
            continue;
        out.push_back({std::move(name), std::move(dflt), std::move(options)});
        i = j - 1;
    }
}

std::vector<DocAttr> all_doc_attrs(const NodeDoc &doc)
{
    std::vector<DocAttr> out;
    scan_attrs(doc.args, true, out);
    scan_attrs(doc.description, false, out);
    return out;
}

/// The first word of the box text: the type as the user wrote it (an alias stays an alias).
std::string type_word(const protocol::NodeView &n)
{
    const auto a = n.text.find_first_not_of(" \t");
    if (a == std::string::npos)
        return n.ty;
    const auto b = n.text.find_first_of(" \t", a);
    return n.text.substr(a, b == std::string::npos ? std::string::npos : b - a);
}
} // namespace

std::vector<std::pair<std::string, std::string>> doc_attrs(const NodeDoc &doc)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (DocAttr &a : all_doc_attrs(doc))
        out.emplace_back(std::move(a.name), std::move(a.dflt));
    return out;
}

std::string attr_help(const NodeDoc &doc, std::string_view name)
{
    std::string out;
    for (const DocAttr &a : all_doc_attrs(doc))
        if (a.name == name) {
            std::string syntax = a.dflt;
            for (const std::string &o : a.options)
                syntax += (syntax.empty() ? "" : "|") + o;
            out = syntax;
        }
    // the description: `@name` and what follows it, to the next `@` or the end of the sentence
    const std::string &d = doc.description;
    const std::string at = "@" + std::string(name);
    for (std::size_t i = d.find(at); i != std::string::npos; i = d.find(at, i + 1)) {
        const std::size_t after = i + at.size();
        if ((i > 0 && name_char(d[i - 1], false)) ||
            (after < d.size() && name_char(d[after], false)))
            continue; // another word that only starts so
        std::size_t end = after;
        while (end < d.size() && d[end] != '@' && d[end] != '\n' &&
               !(d[end] == '.' && (end + 1 == d.size() || d[end + 1] == ' ')))
            ++end;
        std::string words = trimmed(d.substr(after, end - after));
        while (!words.empty() &&
               (words.back() == ',' || words.back() == ';' || words.back() == ':'))
            words.pop_back();
        if (words.size() > 90)
            words = words.substr(0, 89) + "\xe2\x80\xa6";
        if (!words.empty() && words != out)
            out += (out.empty() ? "" : " \xe2\x80\x94 ") + words;
        break;
    }
    return out;
}

std::vector<AttrRow> attr_rows(const protocol::NodeView &n, const NodeDoc *doc)
{
    const bool note = n.widget && *n.widget == "note";
    const auto own_field = [&](const std::string &name) {
        return (name == "code" && (has_code(n.ty) || n.ty == "esp32" || n.ty == "esp32s3" ||
                                   n.ty == "blackpill" || n.ty == "pico2")) ||
               (note && (name == "text" || name == "tone"));
    };
    std::vector<AttrRow> rows;
    if (doc)
        for (DocAttr &a : all_doc_attrs(*doc)) {
            if (own_field(a.name))
                continue;
            AttrRow r{a.name, {}, a.dflt, false, std::move(a.options)};
            if (const auto it = n.attrs.find(a.name); it != n.attrs.end()) {
                r.text = attr_text(it->second);
                r.set = true;
            }
            rows.push_back(std::move(r));
        }
    for (const auto &[name, v] : n.attrs) { // std::map: by name
        if (own_field(name) ||
            std::ranges::any_of(rows, [&](const AttrRow &r) { return r.name == name; }))
            continue;
        rows.push_back({name, attr_text(v), {}, true, {}});
    }
    return rows;
}

std::vector<DocArg> doc_args(const NodeDoc &doc)
{
    std::vector<DocArg> out;
    const std::string &s = doc.args;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char open = s[i];
        if (open != '<' && open != '[')
            continue;
        const char close = open == '<' ? '>' : ']';
        const auto end = s.find(close, i + 1);
        if (end == std::string::npos)
            break;
        const std::string inner = trimmed(s.substr(i + 1, end - i - 1));
        i = end;
        if (inner.empty() || inner[0] == '@')
            continue; // an attribute
        DocArg a;
        a.required = open == '<';
        const auto eq = inner.find('=');
        a.name = trimmed(inner.substr(0, eq));
        if (eq != std::string::npos)
            a.dflt = trimmed(inner.substr(eq + 1));
        a.options = alternatives(a.name);
        if (!a.options.empty())
            a.name.clear();
        if (is_list_marker(a.name)) {
            a.variadic = true;
            a.name = trimmed(a.name.substr(0, a.name.find_first_of(".\xe2")));
        }
        out.push_back(std::move(a));
        if (out.back().variadic)
            break;
    }
    return out;
}

std::optional<std::size_t> arg_of_inlet(const NodeDoc &doc, std::string_view inlet)
{
    if (inlet.empty())
        return std::nullopt;
    const std::vector<DocArg> args = doc_args(doc);
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string &a = args[i].name;
        if (a.empty() || args[i].variadic)
            continue;
        // the name, or the name with a unit after a dash
        if (a == inlet ||
            (a.size() > inlet.size() && a.starts_with(inlet) && a[inlet.size()] == '-'))
            return i;
    }
    return std::nullopt;
}

std::vector<ArgRow> arg_rows(const protocol::NodeView &n, const NodeDoc *doc)
{
    std::vector<ArgRow> rows;
    if (has_code(n.ty))
        return rows; // their arguments are the code
    const std::vector<DocArg> docs = doc ? doc_args(*doc) : std::vector<DocArg>{};
    std::size_t fixed = docs.size();
    if (fixed && docs.back().variadic)
        --fixed;
    const std::size_t count = std::max(fixed, n.args.size());
    for (std::size_t i = 0; i < count; ++i) {
        ArgRow r;
        if (i < fixed) {
            const DocArg &d = docs[i];
            r.name = d.name;
            r.hint = d.required && d.dflt.empty() ? "required" : d.dflt;
            r.options = d.options;
        } else if (!docs.empty() && docs.back().variadic) {
            r.name = docs.back().name;
        }
        if (r.name.empty())
            r.name = "arg " + std::to_string(i + 1);
        if (i < n.args.size()) {
            r.text = attr_text(n.args[i]);
            r.set = true;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

std::optional<std::string> text_with_arg(const protocol::NodeView &n, const NodeDoc *doc,
                                         std::size_t index, const std::string &text)
{
    std::vector<Value> args = n.args;
    const auto v = attr_value(text);
    if (!v) {
        if (index + 1 != args.size())
            return std::nullopt; // only the last argument can be taken away
        args.pop_back();
    } else {
        if (index >= args.size()) {
            const std::vector<DocArg> docs = doc ? doc_args(*doc) : std::vector<DocArg>{};
            for (std::size_t k = args.size(); k < index; ++k) {
                if (k >= docs.size() || docs[k].dflt.empty())
                    return std::nullopt; // a gap with nothing to fill it
                args.push_back(parse_value(docs[k].dflt));
            }
            args.push_back(*v);
        } else {
            args[index] = *v;
        }
    }
    if (args == n.args)
        return std::nullopt;
    return format_box(type_word(n), args, n.attrs);
}

std::string attr_text(const Value &v)
{
    if (const auto *s = v.get_if<StringPtr>())
        return "\"" + std::string(**s) + "\"";
    if (v == Value::bang())
        return {};
    return to_string(v);
}

std::optional<Value> attr_value(const std::string &text)
{
    if (text.find_first_not_of(" \t") == std::string::npos)
        return std::nullopt;
    return parse_value(text);
}

bool valid_attr_name(const std::string &name) noexcept
{
    if (name.empty() || !name_char(name[0], true))
        return false;
    return std::ranges::all_of(name, [](char c) { return name_char(c, false); });
}

bool has_code(const std::string &type) noexcept
{
    return type == "py" || type == "formula" || type == "expr";
}

namespace {
std::string text_of(const Value &v)
{
    if (const auto *s = v.get_if<StringPtr>())
        return std::string(**s);
    return to_string(v);
}
} // namespace

std::string code_text(const protocol::NodeView &n)
{
    if (const auto it = n.attrs.find("code"); it != n.attrs.end()) {
        if (const auto *l = it->second.get_if<ListPtr>()) {
            std::string out;
            for (std::size_t i = 0; i < (*l)->size(); ++i)
                out += (i ? "\n" : "") + text_of((**l)[i]);
            return out;
        }
        return text_of(it->second);
    }
    std::string out;
    for (std::size_t i = 0; i < n.args.size(); ++i)
        out += (i ? " " : "") + text_of(n.args[i]);
    return out;
}

Value code_value(const std::string &text)
{
    std::vector<Value> lines;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const auto nl = text.find('\n', pos);
        lines.push_back(Value::string(text.substr(pos, nl == std::string::npos ? nl : nl - pos)));
        if (nl == std::string::npos)
            break;
        pos = nl + 1;
    }
    return Value::list(std::move(lines));
}

std::vector<PortRef> watched_outlets(const protocol::Snapshot &snap,
                                     const std::vector<NodeId> &selection)
{
    std::vector<PortRef> out;
    if (selection.size() != 1)
        return out;
    const auto *n = snap.node(selection.front());
    if (!n)
        return out;
    for (std::size_t i = 0; i < n->ports.outlets.size(); ++i)
        out.push_back(PortRef{n->id, static_cast<std::uint16_t>(i)});
    return out;
}

std::size_t reorder_index(std::size_t current, std::size_t total, bool later) noexcept
{
    if (total == 0)
        return 0;
    if (later)
        return std::min(current + 1, total - 1);
    return current == 0 ? 0 : current - 1;
}

} // namespace hy::editor
