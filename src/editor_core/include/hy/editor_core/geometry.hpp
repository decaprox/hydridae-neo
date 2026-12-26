// The geometry of the patch canvas (06-editor §4, §5; normative): sizes of boxes and widgets,
// port positions, orthogonal connection routes, hit testing, the colour class of a port type.
// Qt-free: plain structs, so that the tests need no display and no Qt (the views of the editor wrap
// these).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hy/protocol/messages.hpp"

namespace hy::editor {

struct Vec2
{
    float x = 0, y = 0;
    friend bool operator==(const Vec2 &, const Vec2 &) = default;
};

struct Rect
{
    float x = 0, y = 0, w = 0, h = 0;
    float right() const noexcept { return x + w; }
    float bottom() const noexcept { return y + h; }
    bool contains(Vec2 p) const noexcept
    {
        return p.x >= x && p.x <= right() && p.y >= y && p.y <= bottom();
    }
    friend bool operator==(const Rect &, const Rect &) = default;
};

// ---------------------------------------------------------------- constants (06 §4)
inline constexpr float node_h = 20;
inline constexpr float pad_x = 6;
inline constexpr float port_w = 9;
inline constexpr float port_h = 3;
inline constexpr float port_spacing = 18;
inline constexpr float font_size = 12;
// The area that catches a port (screen pixels, owner's request 2026-12-01: no need to hit the
// 9x3 mark exactly): half the width, and how far it reaches outside / inside the box edge.
inline constexpr float port_hit_x = 10;
inline constexpr float port_hit_outside = 9;
inline constexpr float port_hit_inside = 6;
inline constexpr float conn_hit = 4;   // distance to a connection, in screen pixels
inline constexpr float route_min = 10; // patch units
inline constexpr float min_zoom = 0.25f;
inline constexpr float max_zoom = 4.0f;
inline constexpr float min_node_w = 30;
inline constexpr float min_widget_side = 10;

/// Screen = offset + patch * zoom.
struct View
{
    Vec2 offset{40, 40};
    float zoom = 1;

    Vec2 to_screen(Vec2 p) const noexcept { return {offset.x + p.x * zoom, offset.y + p.y * zoom}; }
    Vec2 to_patch(Vec2 s) const noexcept
    {
        return {(s.x - offset.x) / zoom, (s.y - offset.y) / zoom};
    }
    /// Multiplies the zoom by `factor` (clamped to [0.25, 4]), keeping the patch point under
    /// `anchor` (a screen position) where it is.
    void zoom_at(Vec2 anchor, float factor) noexcept;
    friend bool operator==(const View &, const View &) = default;
};

/// The width of a text in a monospace font: 0.6 em per character (a code point), not the font's
/// metrics, so that the geometry does not depend on the font or the system.
float mono_width(std::string_view text, float size) noexcept;

/// Default size of a widget kind in patch units (06 §7); `{0, 0}` for a kind that is not a
/// widget. `@size w h` (>= 10x10) overrides; `@orient` and the number of items change some kinds.
Vec2 widget_default_size(std::string_view kind, const std::map<std::string, Value> &attrs,
                         const std::vector<Value> &args);

/// Whether the node is drawn under all others and is hit last (a note, 06 §7).
bool is_underlay(const protocol::NodeView &n) noexcept;

/// The size of a widget node in patch units: `@size` or the default, then at least what its ports
/// need.
Vec2 widget_size(const protocol::NodeView &n);

/// The box of a node on the screen. Widgets use their own size; other nodes the text width, the
/// ports and 30 units, as the table of 06 §4 says.
Rect node_rect(const protocol::NodeView &n, const View &v);

/// Port positions on the screen: inlets on the top edge, outlets on the bottom one; `count` ports
/// are spread between the two half-port margins (a single port sits at the left edge).
Vec2 inlet_pos(const Rect &r, std::size_t index, std::size_t count, float zoom);
Vec2 outlet_pos(const Rect &r, std::size_t index, std::size_t count, float zoom);

/// An orthogonal route from an outlet `a` to an inlet `b` (screen coordinates): the corner points
/// in order, `a` first and `b` last. `frac` places the horizontal part between the two (0.5 for a
/// single connection, see `fan_out_fractions`); `left_edge` is the screen x of the left side of
/// the leftmost of the two boxes, for the feedback route.
std::vector<Vec2> route(Vec2 a, Vec2 b, float frac, float left_edge, float zoom);

/// route(), keeping off `boxes` (the screen rectangles of the other nodes): when the plain route
/// goes through one, the horizontal run is moved to another height between the boxes, the
/// nearest to `frac`'s; failing that, the wire goes down beside them (two more corners). The
/// route crossing the fewest boxes wins, then the shortest; the plain one when none is better.
std::vector<Vec2> route_around(Vec2 a, Vec2 b, float frac, float left_edge, float zoom,
                               const std::vector<Rect> &boxes);

/// The `frac` of every branch of one outlet: branches going to the same side are sorted by
/// `|b.x - a.x|` (the farthest turns first); branches to different sides share 0.5. Returns one
/// number per input `b.x`, in input order.
std::vector<float> fan_out_fractions(float ax, const std::vector<float> &bx);

/// The distance from `p` to the nearest segment of the polyline.
float distance_to_route(Vec2 p, const std::vector<Vec2> &route);

/// The topmost port whose catching area (`port_hit_*` around the port's mark) holds the screen
/// point `p`, the nearest one of the node; among the ports of the given nodes (drawn in order:
/// the last one is on top). `nodes` are the snapshot's nodes.
struct PortRef2
{
    std::size_t node_index = 0; // into `nodes`
    bool is_outlet = false;
    std::size_t port = 0;
    friend bool operator==(const PortRef2 &, const PortRef2 &) = default;
};
std::optional<PortRef2> hit_port(const std::vector<protocol::NodeView> &nodes, const View &v,
                                 Vec2 p);
/// The tooltip of a port (06 §5): `inlet|hot inlet|cold inlet|outlet N: name (type)`, then the
/// description of the port on the next line.
std::string port_tooltip(const protocol::NodeView &n, const PortRef2 &p);

/// The index of the topmost node whose box contains `p`.
std::optional<std::size_t> hit_node(const std::vector<protocol::NodeView> &nodes, const View &v,
                                    Vec2 p);

// ---------------------------------------------------------------- the drawing (editor-style §4.12)
// Screen pixels.
inline constexpr float dim_arrow_length = 6;
inline constexpr float dim_arrow_width = 4.4f;
inline constexpr float dim_tick = 8;        // an extension tick across the line
inline constexpr float dim_text_gap = 5;    // between the line and its number
inline constexpr float dim_offset = 16;     // from the selected object to its dimension line
inline constexpr float dim_arrows_min = 26; // a shorter line has no arrows inside it
inline constexpr float dim_label_room = 14; // what the number takes beside its line
inline constexpr float hop_radius = 6;      // the arc of a wire over a wire

/// A dimension line between two points of one row or one column: the line, filled arrows with the
/// tips on the extension ticks, and where the number stands: `label` is the middle of the side of
/// the text that faces the line (above a horizontal line; left of a vertical one, the text turned
/// by -90 degrees).
struct DimensionLine
{
    bool vertical = false;
    Vec2 a, b; // the ends, left to right or top to bottom
    bool arrows = true;
    std::array<std::array<Vec2, 3>, 2> arrow{}; // tip first
    std::array<std::array<Vec2, 2>, 2> tick{};
    Vec2 label;
};
DimensionLine dimension_line(Vec2 a, Vec2 b);

/// The two dimensions of a selected object (both on the screen): its width under it and its height
/// to the right, `below` and `beside` pixels away. A line that would leave `view` goes to the
/// opposite side of the object.
struct ObjectDimensions
{
    DimensionLine width, height;
};
ObjectDimensions object_dimensions(const Rect &object, const Rect &view, float below = dim_offset,
                                   float beside = dim_offset);

/// Where a horizontal run of a wire passes over the vertical run of another one (editor-style
/// §4.12.5).
struct Hop
{
    std::size_t segment = 0; // the horizontal segment of the route: from point `segment`
    Vec2 at;                 // the crossing, the centre of the half circle
    friend bool operator==(const Hop &, const Hop &) = default;
};
/// The hops of every route, in the order they are met walking the route. A crossing counts only
/// strictly inside both segments, far enough from the ends of the horizontal one for the arc: a
/// corner, a branch point or two runs that only touch give none. Hops that would overlap are
/// thinned out.
std::vector<std::vector<Hop>> wire_hops(const std::vector<std::vector<Vec2>> &routes,
                                        float radius = hop_radius);

/// Which colour of data a port type is drawn in (06 §5, M12-01): similar types share a colour.
/// `Look::port` turns the class into a colour of the theme.
enum class PortClass : std::uint8_t {
    Number, ///< Int, Float, Number, Quantity
    Bang,   ///< Bang
    Bool,   ///< Bool
    Text,   ///< Symbol, String
    List,   ///< List, Dict
    Array,  ///< Array, Waveform, Digital, Image, Bytes
    Error,  ///< Error
    Any,    ///< Any, Timestamp
};
PortClass port_class(PortType t) noexcept;

} // namespace hy::editor
