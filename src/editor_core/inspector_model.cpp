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

/// Every `@name` of `text`, with what follows it inside the same `[...]` (the default).
void scan_attrs(const std::string &text, bool in_syntax,
                std::vector<std::pair<std::string, std::string>> &out)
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
        if (in_syntax) {
            const auto close = text.find_first_of("]>", j);
            const auto open = text.rfind('[', i);
            if (close != std::string::npos && open != std::string::npos &&
                text.find(']', open) >= i) {
                dflt = text.substr(j, close - j);
                const auto a = dflt.find_first_not_of(' '), b = dflt.find_last_not_of(' ');
                dflt = a == std::string::npos ? std::string() : dflt.substr(a, b - a + 1);
                if (dflt.find('@') != std::string::npos || dflt.find('|') != std::string::npos ||
                    dflt.find("...") != std::string::npos ||
                    dflt.find("\xe2\x80\xa6") != std::string::npos)
                    dflt.clear(); // a choice or a list: no single default
            }
        }
        if (name.empty() ||
            std::ranges::any_of(out, [&](const auto &p) { return p.first == name; }))
            continue;
        out.emplace_back(std::move(name), std::move(dflt));
        i = j - 1;
    }
}
} // namespace

std::vector<std::pair<std::string, std::string>> doc_attrs(const NodeDoc &doc)
{
    std::vector<std::pair<std::string, std::string>> out;
    scan_attrs(doc.args, true, out);
    scan_attrs(doc.description, false, out);
    return out;
}

std::vector<AttrRow> attr_rows(const protocol::NodeView &n, const NodeDoc *doc)
{
    const bool note = n.widget && *n.widget == "note";
    const auto own_field = [&](const std::string &name) {
        return (name == "code" && has_code(n.ty)) || (note && (name == "text" || name == "tone"));
    };
    std::vector<AttrRow> rows;
    if (doc)
        for (const auto &[name, dflt] : doc_attrs(*doc)) {
            if (own_field(name))
                continue;
            AttrRow r{name, {}, dflt, false};
            if (const auto it = n.attrs.find(name); it != n.attrs.end()) {
                r.text = attr_text(it->second);
                r.set = true;
            }
            rows.push_back(std::move(r));
        }
    for (const auto &[name, v] : n.attrs) { // std::map: by name
        if (own_field(name) ||
            std::ranges::any_of(rows, [&](const AttrRow &r) { return r.name == name; }))
            continue;
        rows.push_back({name, attr_text(v), {}, true});
    }
    return rows;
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
