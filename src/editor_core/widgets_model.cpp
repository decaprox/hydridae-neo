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

bool mouse_driven(std::string_view k) noexcept
{
    return k == "button" || k == "message" || k == "toggle" || k == "number" || k == "slider" ||
           k == "knob" || k == "radio" || k == "video";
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
    if (kind_ == "toggle")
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

} // namespace hy::editor
