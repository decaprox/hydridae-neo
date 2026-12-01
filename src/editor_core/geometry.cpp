#include "hy/editor_core/geometry.hpp"

#include <algorithm>
#include <cmath>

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
                    const Vec2 c = outlet ? outlet_pos(r, k, count, v.zoom)
                                          : inlet_pos(r, k, count, v.zoom);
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

std::array<std::uint8_t, 3> port_color(PortType t) noexcept
{
    switch (t) {
    case PortType::Bang:
        return {230, 190, 60};
    case PortType::Bool:
        return {200, 120, 200};
    case PortType::Int:
    case PortType::Float:
    case PortType::Number:
    case PortType::Quantity:
        return {70, 180, 170};
    case PortType::Symbol:
    case PortType::String:
        return {150, 120, 230};
    case PortType::List:
    case PortType::Dict:
        return {230, 140, 70};
    case PortType::Array:
    case PortType::Waveform:
    case PortType::Digital:
    case PortType::Image:
    case PortType::Bytes:
        return {80, 140, 230};
    case PortType::Error:
        return {220, 60, 60};
    case PortType::Any:
    case PortType::Timestamp:
        return {150, 150, 150};
    }
    return {150, 150, 150};
}

} // namespace hy::editor
