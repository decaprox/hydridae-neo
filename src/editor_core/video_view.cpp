#include "hy/editor_core/video_view.hpp"

#include <algorithm>
#include <cmath>

namespace hy::editor {

Rect VideoView::fit(Rect widget, double fw, double fh)
{
    if (fw <= 0 || fh <= 0)
        return widget;
    const double s = std::min(widget.w / fw, widget.h / fh);
    const auto w = static_cast<float>(fw * s), h = static_cast<float>(fh * s);
    return {widget.x + (widget.w - w) / 2, widget.y + (widget.h - h) / 2, w, h};
}

namespace {
/// The region of `zoom` centred at (cx, cy) as far as the frame lets it.
FrameRect region(double zoom, double cx, double cy, double fw, double fh)
{
    const double w = fw / zoom, h = fh / zoom;
    return {std::clamp(cx - w / 2, 0.0, fw - w), std::clamp(cy - h / 2, 0.0, fh - h), w, h};
}
} // namespace

FrameRect VideoView::visible(double fw, double fh) const
{
    return region(zoom, cx < 0 ? fw / 2 : cx, cy < 0 ? fh / 2 : cy, fw, fh);
}

std::optional<Vec2> VideoView::to_frame(Vec2 screen, Rect widget, double fw, double fh) const
{
    const Rect f = fit(widget, fw, fh);
    if (f.w <= 0 || f.h <= 0 || screen.x < f.x || screen.y < f.y || screen.x >= f.x + f.w ||
        screen.y >= f.y + f.h)
        return std::nullopt;
    const FrameRect v = visible(fw, fh);
    return Vec2{static_cast<float>(v.x + (screen.x - f.x) / f.w * v.w),
                static_cast<float>(v.y + (screen.y - f.y) / f.h * v.h)};
}

void VideoView::centre_at(double x, double y, double fw, double fh)
{
    zoom = std::clamp(zoom, 1.0, 32.0);
    const FrameRect v = region(zoom, x, y, fw, fh);
    cx = v.x + v.w / 2;
    cy = v.y + v.h / 2;
}

void VideoView::zoom_at(Vec2 screen, double factor, Rect widget, double fw, double fh)
{
    const Rect f = fit(widget, fw, fh);
    const FrameRect before = visible(fw, fh);
    // the frame point under the cursor (the cursor may be outside the frame: clamp its share)
    const double sx = std::clamp((screen.x - f.x) / f.w, 0.0f, 1.0f);
    const double sy = std::clamp((screen.y - f.y) / f.h, 0.0f, 1.0f);
    const double px = before.x + sx * before.w, py = before.y + sy * before.h;
    zoom = std::clamp(zoom * factor, 1.0, 32.0);
    const double w = fw / zoom, h = fh / zoom;
    centre_at(px - sx * w + w / 2, py - sy * h + h / 2, fw, fh);
}

void VideoView::pan(Vec2 delta, Rect widget, double fw, double fh)
{
    const Rect f = fit(widget, fw, fh);
    const FrameRect v = visible(fw, fh);
    centre_at(v.x + v.w / 2 - delta.x / f.w * v.w, v.y + v.h / 2 - delta.y / f.h * v.h, fw, fh);
}

Value VideoView::view_value(double fw, double fh) const
{
    const FrameRect v = visible(fw, fh);
    const auto i = [](double x) { return Value::from(static_cast<std::int64_t>(std::lround(x))); };
    return Value::list({i(v.x), i(v.y), i(std::max(v.w, 1.0)), i(std::max(v.h, 1.0))});
}

std::optional<std::pair<double, double>> frame_size(const Value &state)
{
    const DictPtr *d = state.get_if<DictPtr>();
    if (!d || !*d)
        return std::nullopt;
    const auto w = (*d)->find(Symbol::intern("w")), h = (*d)->find(Symbol::intern("h"));
    if (w == (*d)->end() || h == (*d)->end())
        return std::nullopt;
    const auto fw = w->second.as_f64(), fh = h->second.as_f64();
    if (!fw || !fh || *fw <= 0 || *fh <= 0)
        return std::nullopt;
    return std::pair{*fw, *fh};
}

std::string probe_label(const Value &state)
{
    const DictPtr *d = state.get_if<DictPtr>();
    if (!d || !*d)
        return {};
    const auto p = (*d)->find(Symbol::intern("probe"));
    if (p == (*d)->end())
        return {};
    const DictPtr *pd = p->second.get_if<DictPtr>();
    if (!pd || !*pd)
        return {};
    const auto get = [&](const char *k) -> const Value * {
        const auto it = (*pd)->find(Symbol::intern(k));
        return it == (*pd)->end() ? nullptr : &it->second;
    };
    const Value *x = get("x"), *y = get("y"), *px = get("px");
    if (!x || !y || !px)
        return {};
    std::string out = to_string(*x) + " " + to_string(*y) + " \xc2\xb7";
    if (const ListPtr *l = px->get_if<ListPtr>(); l && *l)
        for (const Value &c : **l)
            out += " " + to_string(c);
    return out;
}

} // namespace hy::editor
