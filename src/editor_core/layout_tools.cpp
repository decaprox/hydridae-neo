#include "hy/editor_core/layout_tools.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace hy::editor {

namespace {

constexpr float eps = 0.01f;

float cx(const Rect &r)
{
    return r.x + r.w / 2;
}
float cy(const Rect &r)
{
    return r.y + r.h / 2;
}

/// Whether two rectangles overlap on the axis along y (`along_y`) or x.
bool overlaps(const Rect &a, const Rect &b, bool along_y)
{
    return along_y ? (a.y < b.bottom() - eps && b.y < a.bottom() - eps)
                   : (a.x < b.right() - eps && b.x < a.right() - eps);
}

} // namespace

Rect bounds_of(const std::vector<Rect> &rects)
{
    if (rects.empty())
        return {};
    float x0 = rects[0].x, y0 = rects[0].y, x1 = rects[0].right(), y1 = rects[0].bottom();
    for (const Rect &r : rects) {
        x0 = std::min(x0, r.x), y0 = std::min(y0, r.y);
        x1 = std::max(x1, r.right()), y1 = std::max(y1, r.bottom());
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

std::vector<Rect> align_rects(const std::vector<Rect> &rects, Align how)
{
    std::vector<Rect> out = rects;
    if (rects.size() < 2)
        return out;
    const Rect b = bounds_of(rects);
    for (Rect &r : out) {
        switch (how) {
        case Align::Left:
            r.x = b.x;
            break;
        case Align::HCenter:
            r.x = cx(b) - r.w / 2;
            break;
        case Align::Right:
            r.x = b.right() - r.w;
            break;
        case Align::Top:
            r.y = b.y;
            break;
        case Align::VMiddle:
            r.y = cy(b) - r.h / 2;
            break;
        case Align::Bottom:
            r.y = b.bottom() - r.h;
            break;
        }
    }
    return out;
}

std::vector<Rect> distribute_rects(const std::vector<Rect> &rects, Distribute how)
{
    std::vector<Rect> out = rects;
    if (rects.size() < 3)
        return out;
    const bool h = how == Distribute::Horizontal;
    // the indices in the order of their position along the axis
    std::vector<std::size_t> order(rects.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return h ? rects[a].x < rects[b].x : rects[a].y < rects[b].y;
    });
    const Rect &first = rects[order.front()], &last = rects[order.back()];
    float inner = h ? last.x - first.right() : last.y - first.bottom();
    for (std::size_t i = 1; i + 1 < order.size(); ++i)
        inner -= h ? rects[order[i]].w : rects[order[i]].h;
    const float gap = inner / static_cast<float>(order.size() - 1);
    float at = h ? first.right() : first.bottom();
    for (std::size_t i = 1; i + 1 < order.size(); ++i) {
        Rect &r = out[order[i]];
        (h ? r.x : r.y) = at + gap;
        at += gap + (h ? r.w : r.h);
    }
    return out;
}

namespace {

/// One axis of a snap. `m0`, `m1` are the extent of the moving rectangle on the axis; `all` the
/// extents of every other object (for edges and centres), `row` those of the objects that share the
/// moving one's row or column (for equal gaps). Returns the smallest correction within `t`.
struct AxisSnap
{
    float delta = 0;
    bool found = false;
};

using Extents = std::vector<std::pair<float, float>>;

AxisSnap snap_axis(float m0, float m1, const Extents &all, Extents row, float t)
{
    AxisSnap best;
    const auto offer = [&](float c) {
        if (std::fabs(c) <= t + eps && (!best.found || std::fabs(c) < std::fabs(best.delta) - eps))
            best = {c, true};
    };
    const float mc = (m0 + m1) / 2, w = m1 - m0;
    // the edges and the centre against the edges and the centre of each other object
    for (const auto &[o0, o1] : all) {
        const float oc = (o0 + o1) / 2;
        for (const float mine : {m0, mc, m1})
            for (const float theirs : {o0, oc, o1})
                offer(theirs - mine);
    }
    // equal gaps: for every two neighbours a < b with a gap g, a place at the same gap beyond
    // either of them, or exactly between them
    std::sort(row.begin(), row.end());
    for (std::size_t i = 0; i + 1 < row.size(); ++i) {
        const auto &[a0, a1] = row[i];
        const auto &[b0, b1] = row[i + 1];
        const float g = b0 - a1;
        if (g < 0)
            continue;
        offer(b1 + g - m0); // after b, the same gap
        offer(a0 - g - m1); // before a, the same gap
        if (g > w)          // between a and b, the same gap on both sides
            offer(a1 + (g - w) / 2 - m0);
    }
    return best;
}

Extents extents(const std::vector<Rect> &others, bool x_axis, const Rect *sharing = nullptr)
{
    Extents out;
    for (const Rect &o : others) {
        // `sharing`: only the objects that overlap it on the other axis (the same row or column)
        if (sharing && !overlaps(*sharing, o, /*along_y=*/x_axis))
            continue;
        out.emplace_back(x_axis ? o.x : o.y, x_axis ? o.right() : o.bottom());
    }
    return out;
}

} // namespace

Snap snap_move(const Rect &moving, Vec2 raw, const std::vector<Rect> &others, float threshold)
{
    Snap out;
    Rect m = moving;
    m.x += raw.x;
    m.y += raw.y;
    // x first against what shares its rows, then y against what shares its columns; the objects
    // for the second axis are chosen after the first correction
    const auto sx =
        snap_axis(m.x, m.right(), extents(others, true), extents(others, true, &m), threshold);
    if (sx.found)
        m.x += sx.delta;
    const auto sy =
        snap_axis(m.y, m.bottom(), extents(others, false), extents(others, false, &m), threshold);
    if (sy.found)
        m.y += sy.delta;
    out.delta = {sx.found ? sx.delta : 0, sy.found ? sy.delta : 0};
    out.guides = guides_of(m, others);
    out.gaps = gaps_of(m, others);
    return out;
}

Snap snap_resize(const Rect &r, Vec2 raw, const std::vector<Rect> &others, float threshold)
{
    Snap out;
    // on each axis: the nearest of the others' edges and centres, and of their sizes
    const auto axis = [&](float start, float size, bool x) {
        float best = threshold + 1, to = size;
        const auto take = [&](float candidate) {
            if (candidate > 0 && std::fabs(candidate - size) < best) {
                best = std::fabs(candidate - size);
                to = candidate;
            }
        };
        for (const Rect &o : others) {
            const float a = x ? o.x : o.y, s = x ? o.w : o.h;
            for (const float edge : {a, a + s / 2, a + s})
                take(edge - start);
            take(s);
        }
        return best <= threshold ? to - size : 0.0f;
    };
    out.delta = {axis(r.x, raw.x, true), axis(r.y, raw.y, false)};
    const Rect m{r.x, r.y, raw.x + out.delta.x, raw.y + out.delta.y};
    // the guides of the edges that moved (right, bottom) and of the centres
    for (const Guide &g : guides_of(m, others))
        if ((g.vertical && (std::fabs(g.at - m.right()) < eps || std::fabs(g.at - cx(m)) < eps)) ||
            (!g.vertical && (std::fabs(g.at - m.bottom()) < eps || std::fabs(g.at - cy(m)) < eps)))
            out.guides.push_back(g);
    // the same size as others: a dimension over each of them and over the rectangle
    bool same_w = false, same_h = false;
    for (const Rect &o : others) {
        if (std::fabs(o.w - m.w) < eps) {
            out.gaps.push_back({true, o.x, o.right(), o.y - 6, o.w});
            same_w = true;
        }
        if (std::fabs(o.h - m.h) < eps) {
            out.gaps.push_back({false, o.y, o.bottom(), o.x - 6, o.h});
            same_h = true;
        }
    }
    if (same_w)
        out.gaps.push_back({true, m.x, m.right(), m.y - 6, m.w});
    if (same_h)
        out.gaps.push_back({false, m.y, m.bottom(), m.x - 6, m.h});
    return out;
}

std::vector<Guide> guides_of(const Rect &r, const std::vector<Rect> &others)
{
    std::vector<Guide> out;
    const auto add = [&](bool vertical, float at, float from, float to) {
        for (Guide &g : out)
            if (g.vertical == vertical && std::fabs(g.at - at) < eps) {
                g.from = std::min(g.from, from), g.to = std::max(g.to, to);
                return;
            }
        out.push_back({vertical, at, from, to});
    };
    for (const Rect &o : others) {
        for (const float mine : {r.x, cx(r), r.right()})
            for (const float theirs : {o.x, cx(o), o.right()})
                if (std::fabs(mine - theirs) < eps)
                    add(true, mine, std::min(r.y, o.y), std::max(r.bottom(), o.bottom()));
        for (const float mine : {r.y, cy(r), r.bottom()})
            for (const float theirs : {o.y, cy(o), o.bottom()})
                if (std::fabs(mine - theirs) < eps)
                    add(false, mine, std::min(r.x, o.x), std::max(r.right(), o.right()));
    }
    return out;
}

std::vector<Gap> gaps_of(const Rect &r, const std::vector<Rect> &others)
{
    std::vector<Gap> out;
    // for each direction the nearest object that overlaps `r` across it
    const Rect *left = nullptr, *right = nullptr, *up = nullptr, *down = nullptr;
    for (const Rect &o : others) {
        if (overlaps(r, o, true)) { // shares rows: left or right of it
            if (o.right() <= r.x + eps && (!left || o.right() > left->right()))
                left = &o;
            if (o.x >= r.right() - eps && (!right || o.x < right->x))
                right = &o;
        }
        if (overlaps(r, o, false)) { // shares columns: above or below it
            if (o.bottom() <= r.y + eps && (!up || o.bottom() > up->bottom()))
                up = &o;
            if (o.y >= r.bottom() - eps && (!down || o.y < down->y))
                down = &o;
        }
    }
    const auto row_mid = [&](const Rect &o) {
        return (std::max(r.y, o.y) + std::min(r.bottom(), o.bottom())) / 2;
    };
    const auto col_mid = [&](const Rect &o) {
        return (std::max(r.x, o.x) + std::min(r.right(), o.right())) / 2;
    };
    if (left)
        out.push_back({true, left->right(), r.x, row_mid(*left), r.x - left->right()});
    if (right)
        out.push_back({true, r.right(), right->x, row_mid(*right), right->x - r.right()});
    if (up)
        out.push_back({false, up->bottom(), r.y, col_mid(*up), r.y - up->bottom()});
    if (down)
        out.push_back({false, r.bottom(), down->y, col_mid(*down), down->y - r.bottom()});
    return out;
}

std::string size_label(const Rect &r)
{
    return std::to_string(static_cast<long>(std::lround(r.w))) + " × " +
           std::to_string(static_cast<long>(std::lround(r.h)));
}

} // namespace hy::editor
