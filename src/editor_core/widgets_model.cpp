#include "hy/editor_core/widgets_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace hy::editor {

namespace {

std::optional<double> num(const Attrs &a, const char *k)
{
    const auto it = a.find(k);
    return it == a.end() ? std::nullopt : it->second.as_f64();
}

std::string text_of(const Value &v)
{
    if (const auto *s = v.get_if<Symbol>())
        return std::string(s->view());
    if (const auto *s = v.get_if<StringPtr>())
        return std::string(**s);
    return {};
}

bool truthy(const Attrs &a, const char *k)
{
    const auto it = a.find(k);
    return it != a.end() && it->second.is_truthy();
}

} // namespace

std::pair<double, double> widget_range(const Attrs &attrs, double lo, double hi)
{
    const double a = num(attrs, "min").value_or(lo);
    const double b = num(attrs, "max").value_or(hi);
    return b <= a ? std::pair{a, a + 1} : std::pair{a, b};
}

int widget_decimals(const Attrs &attrs)
{
    if (const auto d = num(attrs, "decimals"))
        return static_cast<int>(std::clamp(*d, 0.0, 12.0));
    return truthy(attrs, "int") ? 0 : 3;
}

std::string fmt_num(double v, int decimals, const std::string &unit)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string out = buf;
    if (!unit.empty())
        out += " " + unit;
    return out;
}

std::string widget_unit(const Attrs &attrs)
{
    const auto it = attrs.find("unit");
    return it == attrs.end() ? std::string() : text_of(it->second);
}

Rgba widget_color(const Attrs &attrs, Rgba dflt)
{
    const auto it = attrs.find("color");
    if (it == attrs.end())
        return dflt;
    const std::string t = text_of(it->second);
    if (t == "red")
        return {230, 60, 60};
    if (t == "green")
        return {60, 210, 90};
    if (t == "blue")
        return {70, 130, 240};
    if (t == "yellow")
        return {240, 210, 60};
    if (t == "orange")
        return {240, 150, 50};
    if (t == "white")
        return {240, 240, 240};
    if (t.size() == 7 && t[0] == '#') {
        unsigned v = 0;
        if (std::sscanf(t.c_str() + 1, "%6x", &v) == 1)
            return {static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8),
                    static_cast<std::uint8_t>(v)};
    }
    return dflt;
}

bool typed_widget(std::string_view kind, bool double_click) noexcept
{
    return (kind == "number" && double_click) || kind == "textedit";
}

std::string typed_text(std::string_view kind, const Value *state)
{
    if (!state || *state == Value::bang())
        return {};
    if (kind == "textedit")
        if (const auto *s = state->get_if<StringPtr>())
            return std::string(**s);
    return to_string(*state);
}

std::optional<Value> typed_value(std::string_view kind, const std::string &text)
{
    if (kind == "textedit")
        return Value::string(text);
    char *end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0')
        return std::nullopt;
    return Value::from(v);
}

bool mouse_driven(std::string_view k) noexcept
{
    return k == "button" || k == "message" || k == "toggle" || k == "valve" || k == "number" ||
           k == "slider" || k == "knob" || k == "radio" || k == "video";
}

WidgetGesture::WidgetGesture(std::string kind, Rect rect, float zoom, Attrs attrs,
                             std::size_t items, Value state, Vec2 press_pos)
    : kind_(std::move(kind))
    , rect_(rect)
    , zoom_(zoom)
    , attrs_(std::move(attrs))
    , items_(items)
    , state_(std::move(state))
    , start_(press_pos)
{
    if (kind_ == "knob") {
        const auto [lo, hi] = widget_range(attrs_, 0, 1);
        knob_t_ = std::clamp((state_.as_f64().value_or(lo) - lo) / (hi - lo), 0.0, 1.0);
    }
}

std::optional<Value> WidgetGesture::slider(Vec2 pos) const
{
    const auto [lo, hi] = widget_range(attrs_, 0, 1);
    const float in = 2 * zoom_;
    const Rect inner{rect_.x + in, rect_.y + in, std::max(rect_.w - 2 * in, 1.0f),
                     std::max(rect_.h - 2 * in, 1.0f)};
    bool vertical = rect_.h > rect_.w;
    if (const auto it = attrs_.find("orient"); it != attrs_.end()) {
        const std::string o = text_of(it->second);
        if (o == "vertical")
            vertical = true;
        else if (o == "horizontal")
            vertical = false;
    }
    const double t = vertical ? 1.0 - (static_cast<double>(pos.y) - inner.y) / inner.h
                              : (static_cast<double>(pos.x) - inner.x) / inner.w;
    return Value::from(lo + std::clamp(t, 0.0, 1.0) * (hi - lo));
}

std::optional<Value> WidgetGesture::on_press()
{
    if (kind_ == "slider")
        return slider(start_);
    return std::nullopt;
}

std::optional<Value> WidgetGesture::on_move(Vec2 pos, bool shift)
{
    if (std::fabs(pos.x - start_.x) > 3 || std::fabs(pos.y - start_.y) > 3)
        dragged_ = true;
    if (kind_ == "slider")
        return slider(pos);
    if (kind_ == "knob") {
        const auto [lo, hi] = widget_range(attrs_, 0, 1);
        const double t = std::clamp(knob_t_ + static_cast<double>(start_.y - pos.y) /
                                                  (150.0 * static_cast<double>(zoom_)),
                                    0.0, 1.0);
        return Value::from(lo + t * (hi - lo));
    }
    if (kind_ == "number" && dragged_) {
        const auto lo = num(attrs_, "min");
        const auto hi = num(attrs_, "max");
        double step = 0.01;
        if (const auto s = num(attrs_, "step"))
            step = *s;
        else if (lo && hi && *lo < *hi)
            step = (*hi - *lo) / 200;
        else if (truthy(attrs_, "int"))
            step = 1;
        const double k = shift ? 0.1 : 1.0;
        return Value::from(state_.as_f64().value_or(0.0) +
                           static_cast<double>(start_.y - pos.y) * step * k);
    }
    return std::nullopt;
}

std::optional<Value> WidgetGesture::on_release(Vec2 pos)
{
    const bool inside = rect_.contains(pos);
    if (kind_ == "button" || kind_ == "message")
        return inside && !dragged_ ? std::optional(Value::bang()) : std::nullopt;
    if (kind_ == "toggle" || kind_ == "valve")
        return inside && !dragged_
                   ? std::optional(Value::from(state_ == Value::bang() || !state_.is_truthy()))
                   : std::nullopt;
    if (kind_ == "radio" && inside && items_ > 0) {
        const float row = (rect_.h - 4 * zoom_) / static_cast<float>(items_);
        const auto i = static_cast<long>(std::floor((pos.y - rect_.y - 2 * zoom_) / row));
        if (i >= 0 && static_cast<std::size_t>(i) < items_)
            return Value::from(static_cast<std::int64_t>(i));
    }
    return std::nullopt;
}

// ----------------------------------------------------------------- notes

std::string note_markdown(const protocol::NodeView &n)
{
    const auto str = [](const Value &v) {
        if (const auto *s = v.get_if<StringPtr>())
            return std::string(**s);
        if (const auto *y = v.get_if<Symbol>())
            return std::string(y->view());
        return to_string(v);
    };
    if (const auto it = n.attrs.find("text"); it != n.attrs.end())
        return str(it->second);
    std::string out;
    for (const Value &a : n.args) {
        if (!out.empty())
            out += ' ';
        out += str(a);
    }
    return out;
}

namespace {

/// The length of the heading marks at the start of a line: "## x" -> 3 (marks and the space).
std::size_t marks_len(const std::string &line, int &level)
{
    std::size_t i = 0;
    while (i < line.size() && line[i] == '#')
        ++i;
    level = 0;
    if (i == 0 || i > 6 || (i < line.size() && line[i] != ' '))
        return 0;
    level = static_cast<int>(i);
    return i < line.size() ? i + 1 : i;
}

} // namespace

std::string note_title(const protocol::NodeView &n)
{
    const std::string md = note_markdown(n);
    std::size_t pos = 0;
    while (pos <= md.size()) {
        const std::size_t end = md.find('\n', pos);
        std::string line = md.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        int level = 0;
        line = line.substr(marks_len(line, level));
        const auto first = line.find_first_not_of(" \t");
        if (first != std::string::npos)
            return line.substr(first);
        if (end == std::string::npos)
            break;
        pos = end + 1;
    }
    return {};
}

std::string note_tone(const protocol::NodeView &n)
{
    if (const auto it = n.attrs.find("tone"); it != n.attrs.end()) {
        const std::string t = text_of(it->second);
        if (t == "weak" || t == "dim")
            return t;
    }
    return "text";
}

int note_level_of_size(int size) noexcept
{
    switch (size) {
    case 1:
        return 3; // M: ###
    case 2:
        return 2; // L: ##
    case 3:
        return 1; // XL: #
    default:
        return 0; // S: a paragraph
    }
}

int note_size_of_level(int level) noexcept
{
    switch (level) {
    case 3:
        return 1;
    case 2:
        return 2;
    case 1:
        return 3;
    default:
        return level > 3 ? 3 : 0;
    }
}

int note_heading_level(const std::string &markdown)
{
    const std::string line = markdown.substr(0, markdown.find('\n'));
    int level = 0;
    marks_len(line, level);
    return level;
}

std::string note_with_heading(const std::string &markdown, int level)
{
    const std::size_t end = markdown.find('\n');
    std::string line = markdown.substr(0, end);
    const std::string rest = end == std::string::npos ? std::string() : markdown.substr(end);
    int old = 0;
    line = line.substr(marks_len(line, old));
    if (level > 0)
        line = std::string(static_cast<std::size_t>(std::min(level, 6)), '#') + ' ' + line;
    return line + rest;
}

} // namespace hy::editor
