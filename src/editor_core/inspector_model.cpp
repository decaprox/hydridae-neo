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
