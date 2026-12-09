#include "hy/editor_core/geometry.hpp"

#include <algorithm>
#include <cmath>

#include "hy/editor_core/math_layout.hpp"

namespace hy::editor {

using protocol::NodeView;

void View::zoom_at(Vec2 anchor, float factor) noexcept
{
    const Vec2 under = to_patch(anchor);
    zoom = std::clamp(zoom * factor, min_zoom, max_zoom);
    offset = {anchor.x - under.x * zoom, anchor.y - under.y * zoom};
}

float mono_width(std::string_view text, float size) noexcept
{
    std::size_t chars = 0;
    for (const char c : text)
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) // not a UTF-8 continuation byte
            ++chars;
    return static_cast<float>(chars) * 0.6f * size;
}

namespace {

bool is_orient(const std::map<std::string, Value> &attrs, std::string_view want)
{
    const auto it = attrs.find("orient");
    if (it == attrs.end())
        return false;
    if (const auto *s = it->second.get_if<Symbol>())
        return s->view() == want;
    return false;
}

} // namespace

Vec2 widget_default_size(std::string_view kind, const std::map<std::string, Value> &attrs,
                         const std::vector<Value> &args)
{
    Vec2 size{0, 0};
    if (kind == "button")
        size = {30, 30};
    else if (kind == "toggle" || kind == "led")
        size = {24, 24};
    else if (kind == "valve")
        size = {44, 24};
    else if (kind == "number")
        size = {80, 22};
    else if (kind == "slider")
        size = is_orient(attrs, "vertical") ? Vec2{24, 120} : Vec2{140, 22};
    else if (kind == "knob")
        size = {50, 50};
    else if (kind == "textedit" || kind == "menu")
        size = {130, 22};
    else if (kind == "radio")
        size = {110, 18.0f * static_cast<float>(std::max<std::size_t>(args.size(), 1)) + 4};
    else if (kind == "display")
        size = {110, 36};
    else if (kind == "gauge")
        size = {130, 100};
    else if (kind == "bar")
        size = is_orient(attrs, "horizontal") ? Vec2{120, 20} : Vec2{22, 100};
    else if (kind == "xy")
        size = {200, 200};
    else if (kind == "histogram")
        size = {240, 140};
    else if (kind == "table" || kind == "textlog")
        size = {240, 150};
    else if (kind == "logic")
        size = {520, 200};
    else if (kind == "video")
        size = {320, 240};
    else if (kind == "chart" || kind == "plot")
        size = {300, 150};
    else if (kind == "note")
        size = {240, 100};
    else if (kind == "scope")
        size = {300, 200};
    else if (kind == "message") {
        // as wide as its text (like a box), with room for the flag on the right
        std::string text;
        for (const Value &a : args)
            text += (text.empty() ? "" : " ") + to_string(a);
        size = {std::max(40.0f, mono_width(text, font_size) + 2 * pad_x + 10), 22};
    }
    return size;
}

Vec2 widget_size(const NodeView &n)
{
    Vec2 size = widget_default_size(n.widget.value_or(""), n.attrs, n.args);
    if (const auto it = n.attrs.find("size"); it != n.attrs.end()) {
        if (const auto *l = it->second.get_if<ListPtr>(); l && (*l)->size() == 2) {
            const auto w = (**l)[0].as_f64();
            const auto h = (**l)[1].as_f64();
            if (w && h)
                size = {std::max(static_cast<float>(*w), min_widget_side),
                        std::max(static_cast<float>(*h), min_widget_side)};
        }
    }
    return size;
}

Rect node_rect(const NodeView &n, const View &v)
{
    const Vec2 top_left = v.to_screen({n.pos[0], n.pos[1]});
    const auto ports = static_cast<float>(std::max(n.ports.inlets.size(), n.ports.outlets.size()));
    if (n.widget) {
        const Vec2 s = widget_size(n);
        return {top_left.x, top_left.y, std::max(s.x, ports * port_spacing) * v.zoom, s.y * v.zoom};
    }
    if (const auto math = formula_layout(n)) { // a `formula` shows its lines typeset
        const float w =
            std::max({math->w * math_em + 2 * math_pad_x, ports * port_spacing, min_node_w});
        const float h = std::max(math->h * math_em + 2 * math_pad_y, node_h);
        return {top_left.x, top_left.y, w * v.zoom, h * v.zoom};
    }
    const float w = std::max({mono_width(n.text, font_size * v.zoom) + 2 * pad_x * v.zoom,
                              ports * port_spacing * v.zoom, min_node_w * v.zoom});
    return {top_left.x, top_left.y, w, node_h * v.zoom};
}

namespace {

Vec2 port_pos(const Rect &r, std::size_t index, std::size_t count, float zoom, float y)
{
    const float half = port_w * zoom / 2;
    if (count <= 1)
        return {r.x + half, y};
    const float t = static_cast<float>(index) / static_cast<float>(count - 1);
    return {r.x + half + t * (r.w - 2 * half), y};
}

} // namespace

Vec2 inlet_pos(const Rect &r, std::size_t index, std::size_t count, float zoom)
{
    return port_pos(r, index, count, zoom, r.y);
}

Vec2 outlet_pos(const Rect &r, std::size_t index, std::size_t count, float zoom)
{
    return port_pos(r, index, count, zoom, r.bottom());
}

std::vector<Vec2> route(Vec2 a, Vec2 b, float frac, float left_edge, float zoom)
{
    const float rm = route_min * zoom;
    if (b.y - a.y < 2 * rm) {
        // a feedback connection: down, left of both boxes, up, right, down
        const float xm = left_edge - rm;
        return {a, {a.x, a.y + rm}, {xm, a.y + rm}, {xm, b.y - rm}, {b.x, b.y - rm}, b};
    }
    if (std::fabs(a.x - b.x) < 0.5f)
        return {a, b};
    const float ym = std::clamp(a.y + (b.y - a.y) * frac, a.y + rm, b.y - rm);
    return {a, {a.x, ym}, {b.x, ym}, b};
}

namespace {

/// Whether the axis-aligned segment p–q passes through the inside of `r`.
bool crosses(Vec2 p, Vec2 q, const Rect &r) noexcept
{
    const float x0 = std::min(p.x, q.x), x1 = std::max(p.x, q.x);
    const float y0 = std::min(p.y, q.y), y1 = std::max(p.y, q.y);
    return x1 > r.x && x0 < r.right() && y1 > r.y && y0 < r.bottom();
}

std::size_t hits(const std::vector<Vec2> &path, const std::vector<Rect> &boxes) noexcept
{
    std::size_t n = 0;
    for (std::size_t i = 0; i + 1 < path.size(); ++i)
        for (const Rect &r : boxes)
            n += crosses(path[i], path[i + 1], r) ? 1 : 0;
    return n;
}

float length(const std::vector<Vec2> &path) noexcept
{
    float l = 0;
    for (std::size_t i = 0; i + 1 < path.size(); ++i)
        l += std::fabs(path[i + 1].x - path[i].x) + std::fabs(path[i + 1].y - path[i].y);
    return l;
}

} // namespace

std::vector<Vec2> route_around(Vec2 a, Vec2 b, float frac, float left_edge, float zoom,
                               const std::vector<Rect> &boxes)
{
    std::vector<Vec2> best = route(a, b, frac, left_edge, zoom);
    if (boxes.empty())
        return best;
    const float rm = route_min * zoom;
    const float gap = rm / 2; // a wire keeps this far from a box
    std::vector<Rect> in;     // the boxes grown by the gap
    in.reserve(boxes.size());
    for (const Rect &r : boxes)
        in.push_back({r.x - gap, r.y - gap, r.w + 2 * gap, r.h + 2 * gap});
    std::size_t best_hits = hits(best, in);
    if (best_hits == 0)
        return best;
    float best_cost = length(best);
    const auto consider = [&](std::vector<Vec2> path, float penalty) {
        const std::size_t h = hits(path, in);
        const float cost = length(path) + penalty;
        if (h < best_hits || (h == best_hits && cost < best_cost)) {
            best = std::move(path);
            best_hits = h;
            best_cost = cost;
        }
    };
    const bool down = b.y - a.y >= 2 * rm;
    if (down) {
        // the horizontal run at another height, between two boxes
        const float lo = a.y + rm, hi = b.y - rm;
        const float want = std::clamp(a.y + (b.y - a.y) * frac, lo, hi);
        std::vector<float> ys{lo, hi};
        for (const Rect &r : boxes) {
            ys.push_back(r.y - rm);
            ys.push_back(r.bottom() + rm);
        }
        for (const float y : ys)
            if (y >= lo && y <= hi)
                consider({a, {a.x, y}, {b.x, y}, b}, std::fabs(y - want));
    }
    if (best_hits == 0)
        return best;
    // a run down (or up) beside the boxes: off the outlet, aside, along, back over the inlet
    const float y1 = a.y + rm, y2 = b.y - rm;
    std::vector<float> xs{left_edge - rm};
    for (const Rect &r : boxes) {
        xs.push_back(r.x - rm);
        xs.push_back(r.right() + rm);
    }
    for (const float x : xs)
        consider({a, {a.x, y1}, {x, y1}, {x, y2}, {b.x, y2}, b}, 2 * rm); // two more corners
    return best;
}

std::vector<float> fan_out_fractions(float ax, const std::vector<float> &bx)
{
    std::vector<float> out(bx.size(), 0.5f);
    for (const bool right : {false, true}) {
        std::vector<std::size_t> side;
        for (std::size_t i = 0; i < bx.size(); ++i)
            if ((bx[i] > ax) == right && bx[i] != ax)
                side.push_back(i);
        // the farthest turns first (the smallest frac)
        std::ranges::stable_sort(side, [&](std::size_t p, std::size_t q) {
            return std::fabs(bx[p] - ax) > std::fabs(bx[q] - ax);
        });
        if (side.size() < 2)
            continue;
        for (std::size_t i = 0; i < side.size(); ++i)
            out[side[i]] =
                0.35f + 0.30f * static_cast<float>(i) / static_cast<float>(side.size() - 1);
    }
    return out;
}

float distance_to_route(Vec2 p, const std::vector<Vec2> &route)
{
    float best = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i + 1 < route.size(); ++i) {
        const Vec2 a = route[i], b = route[i + 1];
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len2 = dx * dx + dy * dy;
        float t = len2 == 0 ? 0 : ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2;
        t = std::clamp(t, 0.0f, 1.0f);
        const float cx = a.x + t * dx - p.x, cy = a.y + t * dy - p.y;
        best = std::min(best, std::sqrt(cx * cx + cy * cy));
    }
    return best;
}

bool is_underlay(const NodeView &n) noexcept
{
    return n.widget && *n.widget == "note";
}

std::optional<PortRef2> hit_port(const std::vector<NodeView> &nodes, const View &v, Vec2 p)
{
    for (const bool under : {false, true}) // notes lie under everything: they come last
        for (std::size_t i = nodes.size(); i-- > 0;) {
            const NodeView &n = nodes[i];
            if (is_underlay(n) != under)
                continue;
            const Rect r = node_rect(n, v);
            std::optional<PortRef2> best;
            float best_d = 1e30f;
            for (const bool outlet : {false, true}) {
                const std::size_t count = outlet ? n.ports.outlets.size() : n.ports.inlets.size();
                for (std::size_t k = 0; k < count; ++k) {
                    const Vec2 c =
                        outlet ? outlet_pos(r, k, count, v.zoom) : inlet_pos(r, k, count, v.zoom);
                    const float dx = p.x - c.x, dy = p.y - c.y;
                    // an inlet sits on the top edge (the box is below it), an outlet on the bottom
                    const float up = outlet ? port_hit_inside : port_hit_outside;
                    const float down = outlet ? port_hit_outside : port_hit_inside;
                    if (std::fabs(dx) > port_hit_x || dy < -up || dy > down)
                        continue;
                    const float d = dx * dx + dy * dy;
                    if (d < best_d) {
                        best_d = d;
                        best = PortRef2{i, outlet, k};
                    }
                }
            }
            if (best)
                return best;
        }
    return std::nullopt;
}

std::string port_tooltip(const NodeView &n, const PortRef2 &p)
{
    const auto &list = p.is_outlet ? n.ports.outlets : n.ports.inlets;
    if (p.port >= list.size())
        return {};
    const PortSpec &spec = list[p.port];
    std::string kind = p.is_outlet ? "outlet" : spec.hot ? "hot inlet" : "cold inlet";
    std::string out = kind + " " + std::to_string(p.port) + ": " + spec.name + " (" +
                      std::string(port_type_name(spec.ty)) + ")";
    if (!spec.description.empty())
        out += "\n" + spec.description;
    return out;
}

std::optional<std::size_t> hit_node(const std::vector<NodeView> &nodes, const View &v, Vec2 p)
{
    for (const bool under : {false, true})
        for (std::size_t i = nodes.size(); i-- > 0;)
            if (is_underlay(nodes[i]) == under && node_rect(nodes[i], v).contains(p))
                return i;
    return std::nullopt;
}

DimensionLine dimension_line(Vec2 a, Vec2 b)
{
    DimensionLine d;
    d.vertical = std::fabs(b.y - a.y) > std::fabs(b.x - a.x);
    if (d.vertical ? b.y < a.y : b.x < a.x)
        std::swap(a, b);
    d.a = a;
    d.b = b;
    const float length = d.vertical ? b.y - a.y : b.x - a.x;
    d.arrows = length >= dim_arrows_min;
    // `along` runs from a to b, `across` is at a right angle to it
    const Vec2 along = d.vertical ? Vec2{0, 1} : Vec2{1, 0};
    const Vec2 across = d.vertical ? Vec2{1, 0} : Vec2{0, 1};
    const auto at = [&](Vec2 from, float u, float v) {
        return Vec2{from.x + along.x * u + across.x * v, from.y + along.y * u + across.y * v};
    };
    for (int end = 0; end < 2; ++end) {
        const Vec2 tip = end == 0 ? a : b;
        const float in = end == 0 ? dim_arrow_length : -dim_arrow_length;
        const auto i = static_cast<std::size_t>(end);
        d.arrow[i] = {tip, at(tip, in, -dim_arrow_width / 2), at(tip, in, dim_arrow_width / 2)};
        d.tick[i] = {at(tip, 0, -dim_tick / 2), at(tip, 0, dim_tick / 2)};
    }
    const Vec2 mid{(a.x + b.x) / 2, (a.y + b.y) / 2};
    d.label = at(mid, 0, -dim_text_gap);
    return d;
}

ObjectDimensions object_dimensions(const Rect &r, const Rect &view, float below, float beside)
{
    float y = r.bottom() + below;
    if (y + dim_tick / 2 > view.bottom())
        y = r.y - below;
    float x = r.right() + beside;
    if (x + dim_tick / 2 > view.right())
        x = r.x - beside;
    return {dimension_line({r.x, y}, {r.right(), y}), dimension_line({x, r.y}, {x, r.bottom()})};
}

std::vector<std::vector<Hop>> wire_hops(const std::vector<std::vector<Vec2>> &routes, float radius)
{
    constexpr float flat = 0.5f; // how far from level a segment may be
    struct Upright
    {
        std::size_t route;
        float x, top, bottom;
    };
    std::vector<Upright> uprights;
    for (std::size_t r = 0; r < routes.size(); ++r)
        for (std::size_t i = 0; i + 1 < routes[r].size(); ++i) {
            const Vec2 a = routes[r][i], b = routes[r][i + 1];
            if (std::fabs(a.x - b.x) < flat && std::fabs(a.y - b.y) >= flat)
                uprights.push_back({r, a.x, std::min(a.y, b.y), std::max(a.y, b.y)});
        }
    std::ranges::sort(uprights, {}, &Upright::x);
    std::vector<std::vector<Hop>> out(routes.size());
    for (std::size_t r = 0; r < routes.size(); ++r)
        for (std::size_t i = 0; i + 1 < routes[r].size(); ++i) {
            const Vec2 a = routes[r][i], b = routes[r][i + 1];
            if (std::fabs(a.y - b.y) >= flat || std::fabs(a.x - b.x) < flat)
                continue;
            const float lo = std::min(a.x, b.x) + radius, hi = std::max(a.x, b.x) - radius;
            std::vector<float> xs;
            for (auto it = std::ranges::upper_bound(uprights, lo, {}, &Upright::x);
                 it != uprights.end() && it->x < hi; ++it)
                if (it->route != r && a.y > it->top + flat && a.y < it->bottom - flat)
                    xs.push_back(it->x);
            if (b.x < a.x) // in the order of the walk
                std::ranges::reverse(xs);
            bool any = false;
            float last = 0;
            for (const float x : xs) {
                if (any && std::fabs(x - last) < 2 * radius)
                    continue;
                out[r].push_back({i, {x, a.y}});
                any = true;
                last = x;
            }
        }
    return out;
}

PortClass port_class(PortType t) noexcept
{
    switch (t) {
    case PortType::Bang:
        return PortClass::Bang;
    case PortType::Bool:
        return PortClass::Bool;
    case PortType::Int:
    case PortType::Float:
    case PortType::Number:
    case PortType::Quantity:
        return PortClass::Number;
    case PortType::Symbol:
    case PortType::String:
        return PortClass::Text;
    case PortType::List:
    case PortType::Dict:
        return PortClass::List;
    case PortType::Array:
    case PortType::Waveform:
    case PortType::Digital:
    case PortType::Image:
    case PortType::Bytes:
        return PortClass::Array;
    case PortType::Error:
        return PortClass::Error;
    case PortType::Any:
    case PortType::Timestamp:
        return PortClass::Any;
    }
    return PortClass::Any;
}

} // namespace hy::editor
