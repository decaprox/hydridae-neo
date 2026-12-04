#include "hy/editor_core/palette.hpp"

#include "hy/editor_core/inspector_model.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <utility>

namespace hy::editor {

namespace {

std::string lower(std::string_view s)
{
    std::string out(s);
    for (char &c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool contains(const std::string &hay, const std::string &needle)
{
    return hay.find(needle) != std::string::npos;
}

} // namespace

std::optional<int> word_rank(const NodeDoc &doc, std::string_view word_in)
{
    const std::string word = lower(word_in);
    const std::string name = lower(doc.name);
    if (name == word)
        return 0;
    if (name.starts_with(word))
        return 1;
    const auto alias = [&](auto pred) {
        return std::ranges::any_of(doc.aliases,
                                   [&](const std::string &a) { return pred(lower(a)); });
    };
    if (alias([&](const std::string &a) { return a.starts_with(word); }))
        return 2;
    if (contains(name, word))
        return 3;
    if (alias([&](const std::string &a) { return contains(a, word); }))
        return 4;
    if (lower(doc.category).starts_with(word))
        return 5;
    if (contains(lower(doc.description), word))
        return 6;
    return std::nullopt;
}

std::vector<const NodeDoc *> search(const std::vector<NodeDoc> &types, std::string_view query)
{
    std::vector<std::string> words;
    std::string cur;
    for (const char c : query) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty())
                words.push_back(std::exchange(cur, {}));
        } else {
            cur += c;
        }
    }
    if (!cur.empty())
        words.push_back(cur);

    std::vector<std::pair<int, const NodeDoc *>> hits;
    for (const NodeDoc &d : types) {
        int sum = 0;
        bool all = true;
        for (const std::string &w : words) {
            const auto r = word_rank(d, w);
            if (!r) {
                all = false;
                break;
            }
            sum += *r;
        }
        if (all)
            hits.emplace_back(sum, &d);
    }
    std::ranges::sort(hits, [](const auto &a, const auto &b) {
        return std::pair(a.first, a.second->name) < std::pair(b.first, b.second->name);
    });
    std::vector<const NodeDoc *> out;
    for (const auto &[rank, d] : hits)
        out.push_back(d);
    return out;
}

std::vector<std::string> category_order(const std::vector<NodeDoc> &types)
{
    static const char *first[] = {"ui", "flow", "math", "time", "store", "array"};
    std::set<std::string> present;
    for (const NodeDoc &d : types)
        present.insert(d.category);
    std::vector<std::string> out;
    for (const char *c : first)
        if (present.erase(c))
            out.push_back(c);
    out.insert(out.end(), present.begin(), present.end());
    return out;
}

const std::vector<std::string_view> &widget_order() noexcept
{
    static const std::vector<std::string_view> order = {
        "button", "message",   "toggle",  "valve", "number",  "slider", "knob",  "textedit",
        "menu",   "radio",     "display", "led",   "gauge",   "bar",    "chart", "plot",
        "xy",     "histogram", "scope",   "table", "textlog", "logic",  "video", "note"};
    return order;
}

std::size_t widget_rank(std::string_view kind) noexcept
{
    const auto &o = widget_order();
    const auto it = std::ranges::find(o, kind);
    return static_cast<std::size_t>(it - o.begin());
}

std::vector<Section> palette_sections(const std::vector<NodeDoc> &types,
                                      const std::vector<const NodeDoc *> &hits, bool empty_query)
{
    std::vector<Section> out;
    for (const std::string &cat : category_order(types)) {
        Section s{cat, {}};
        for (const NodeDoc *d : hits)
            if (d->category == cat)
                s.items.push_back(d);
        if (s.items.empty())
            continue;
        if (empty_query && cat == "ui")
            std::ranges::stable_sort(s.items, [](const NodeDoc *a, const NodeDoc *b) {
                return std::pair(widget_rank(a->name), a->name) <
                       std::pair(widget_rank(b->name), b->name);
            });
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<std::string> doc_attributes(const NodeDoc &doc)
{
    std::vector<std::string> out;
    const std::string d = doc.args + " " + doc.description;
    for (std::size_t i = 0; i < d.size(); ++i) {
        if (d[i] != '@' || (i > 0 && (std::isalnum(static_cast<unsigned char>(d[i - 1])) != 0)))
            continue;
        std::size_t j = i + 1;
        while (j < d.size() && (std::isalnum(static_cast<unsigned char>(d[j])) != 0 || d[j] == '_'))
            ++j;
        if (j == i + 1)
            continue;
        std::string name = d.substr(i, j - i);
        if (std::ranges::find(out, name) == out.end())
            out.push_back(std::move(name));
    }
    return out;
}

namespace {

const NodeDoc *find_type(const std::vector<NodeDoc> &types, std::string_view word)
{
    for (const NodeDoc &d : types)
        if (d.name == word || std::ranges::find(d.aliases, word) != d.aliases.end())
            return &d;
    return nullptr;
}

} // namespace

BoxHint box_hint(const std::vector<NodeDoc> &types, std::string_view text)
{
    BoxHint out;
    const std::size_t sp = text.find(' ');
    if (sp == std::string_view::npos) {
        const std::string w = lower(text);
        std::vector<std::pair<std::string, const NodeDoc *>> hits;
        for (const NodeDoc &d : types) {
            if (lower(d.name).starts_with(w))
                hits.emplace_back(d.name, &d);
            for (const std::string &a : d.aliases)
                if (lower(a).starts_with(w))
                    hits.emplace_back(a, &d);
        }
        std::ranges::sort(hits, [](const auto &a, const auto &b) {
            return std::pair(a.first.size(), a.first) < std::pair(b.first.size(), b.first);
        });
        if (!w.empty())
            for (const auto &[name, d] : hits) {
                if (out.items.size() >= max_suggestions)
                    break;
                out.items.push_back(
                    {name, name == d->name ? name : name + " → " + d->name, d->description});
            }
        if (const NodeDoc *d = find_type(types, text)) {
            out.signature = d->name + (d->args.empty() ? "" : " " + d->args);
            out.summary = d->description;
        }
        return out;
    }
    const NodeDoc *d = find_type(types, text.substr(0, sp));
    if (!d)
        return out;
    out.signature = d->name + (d->args.empty() ? "" : " " + d->args);
    for (const std::string &a : doc_attributes(*d))
        if (d->args.find(a) == std::string::npos) // those of the syntax are there already
            out.signature += " " + a;
    out.summary = d->description;
    const std::size_t last = text.rfind(' ');
    const std::string_view word = text.substr(last + 1);
    out.head = std::string(text.substr(0, last + 1));
    if (word.starts_with('@')) {
        for (const std::string &a : doc_attributes(*d)) {
            if (out.items.size() >= max_suggestions)
                break;
            if (lower(a).starts_with(lower(word)) && a != word)
                out.items.push_back({a, a, attr_help(*d, std::string_view(a).substr(1))});
        }
    }
    return out;
}

Shift add_shift(std::size_t added) noexcept
{
    const auto k = static_cast<float>(added % 8);
    return {18 * k, 26 * k};
}

} // namespace hy::editor
