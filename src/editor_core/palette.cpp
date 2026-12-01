#include "hy/editor_core/palette.hpp"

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
        "button", "toggle", "number", "slider",    "knob",  "textedit", "menu",
        "radio",  "display", "led",   "gauge",     "bar",   "chart",    "plot",
        "xy",     "histogram", "table", "textlog", "logic", "video", "note"};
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

Shift add_shift(std::size_t added) noexcept
{
    const auto k = static_cast<float>(added % 8);
    return {18 * k, 26 * k};
}

} // namespace hy::editor
