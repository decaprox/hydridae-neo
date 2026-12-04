// Alignment, distribution, snapping, guides, gaps and size labels (M12-06): pure functions.
#include "catch_amalgamated.hpp"
#include "hy/editor_core/layout_tools.hpp"

using namespace hy::editor;

namespace {
bool near(float a, float b)
{
    return std::fabs(a - b) < 0.001f;
}
} // namespace

TEST_CASE("the bounds of rectangles", "[layout]")
{
    REQUIRE(bounds_of({}) == Rect{});
    REQUIRE(bounds_of({{10, 20, 30, 40}}) == Rect{10, 20, 30, 40});
    const Rect b = bounds_of({{0, 0, 10, 10}, {50, 30, 20, 5}, {-5, 8, 4, 4}});
    REQUIRE(b == Rect{-5, 0, 75, 35});
}

TEST_CASE("align moves the objects to an edge or the centre of the group, sizes stay", "[layout]")
{
    const std::vector<Rect> in = {{10, 10, 30, 20}, {60, 50, 10, 40}, {30, 5, 50, 10}};
    // bounds: x 10..80, y 5..90
    auto out = align_rects(in, Align::Left);
    for (std::size_t i = 0; i < in.size(); ++i) {
        REQUIRE(out[i].x == 10);
        REQUIRE(out[i].y == in[i].y);
        REQUIRE(out[i].w == in[i].w);
    }
    out = align_rects(in, Align::Right);
    for (const Rect &r : out)
        REQUIRE(near(r.right(), 80));
    out = align_rects(in, Align::HCenter);
    for (const Rect &r : out)
        REQUIRE(near(r.x + r.w / 2, 45));
    out = align_rects(in, Align::Top);
    for (const Rect &r : out)
        REQUIRE(r.y == 5);
    out = align_rects(in, Align::Bottom);
    for (const Rect &r : out)
        REQUIRE(near(r.bottom(), 90));
    out = align_rects(in, Align::VMiddle);
    for (const Rect &r : out)
        REQUIRE(near(r.y + r.h / 2, 47.5f));
    // one object, nothing to align to
    REQUIRE(align_rects({in[0]}, Align::Right) == std::vector<Rect>{in[0]});
    REQUIRE(align_rects({}, Align::Right).empty());
}

TEST_CASE("distribute makes the gaps equal and keeps the outer two where they are", "[layout]")
{
    // three boxes of width 10 at 0, 15 and 100: the middle one goes to 50 (gaps of 40)
    const std::vector<Rect> in = {{0, 0, 10, 10}, {15, 3, 10, 10}, {100, 7, 10, 10}};
    const auto out = distribute_rects(in, Distribute::Horizontal);
    REQUIRE(out[0] == in[0]);
    REQUIRE(out[2] == in[2]);
    REQUIRE(near(out[1].x, 50));
    REQUIRE(out[1].y == 3); // the other axis is untouched
    REQUIRE(near(out[1].x - out[0].right(), out[2].x - out[1].right()));
    // the input order is not the order of position: the result keeps the input order
    const std::vector<Rect> mixed = {
        {100, 0, 10, 10}, {0, 0, 10, 10}, {15, 0, 10, 10}, {70, 0, 20, 10}};
    const auto m = distribute_rects(mixed, Distribute::Horizontal);
    REQUIRE(m[0].x == 100); // the last in position stays
    REQUIRE(m[1].x == 0);   // the first stays
    // sorted: 0 (w10), then 15 (w10) and 70 (w20), then 100: free space 100-10 - 10 - 20 = 60 / 3 =
    // 20
    REQUIRE(near(m[2].x, 30));
    REQUIRE(near(m[3].x, 60));
    // vertical
    const std::vector<Rect> v = {{0, 0, 10, 10}, {0, 12, 10, 20}, {0, 90, 10, 10}};
    const auto vo = distribute_rects(v, Distribute::Vertical);
    REQUIRE(near(vo[1].y, 40)); // (90 - 10 - 20) / 2 = 30 of gap on each side: 10 + 30
    REQUIRE(near(vo[1].y - vo[0].bottom(), vo[2].y - vo[1].bottom()));
    // fewer than three: unchanged
    REQUIRE(distribute_rects({in[0], in[1]}, Distribute::Horizontal) ==
            std::vector<Rect>{in[0], in[1]});
}

TEST_CASE("a move snaps to the edges and the centres of the others within the threshold",
          "[layout]")
{
    const Rect fixed{100, 100, 60, 20};
    // moving: a box 40 x 20 dropped 3 units off the left edge of `fixed`, 30 below it
    const Rect moving{0, 0, 40, 20};
    auto s = snap_move(moving, {97, 150}, {fixed}, 4);
    REQUIRE(near(s.delta.x, 3)); // left to left
    REQUIRE(s.delta.y == 0);     // 150 is nowhere near an edge of the other one
    // the guide of the shared left edge runs over both
    REQUIRE(!s.guides.empty());
    bool found = false;
    for (const Guide &g : s.guides)
        found = found || (g.vertical && near(g.at, 100));
    REQUIRE(found);
    // too far: no snap
    s = snap_move(moving, {85, 150}, {fixed}, 4);
    REQUIRE(s.delta == Vec2{0, 0});
    REQUIRE(s.guides.empty());
    // the centres: 40 wide at x=87 has its centre at 107, the other's is at 130 — not within reach;
    // at 108 the centre is 128: 2 units from 130
    s = snap_move(moving, {108, 400}, {fixed}, 4);
    REQUIRE(near(s.delta.x, 2));
    // right to right, bottom to bottom, middle to middle
    s = snap_move(moving, {121, 101}, {fixed}, 4); // right 161 vs 160, top 101 vs 100
    REQUIRE(near(s.delta.x, -1));
    REQUIRE(near(s.delta.y, -1));
    // the nearer of two candidates wins
    const Rect other{100, 300, 60, 20};
    s = snap_move(moving, {96, 400}, {fixed, other}, 6);
    REQUIRE(near(s.delta.x, 4)); // left to left of either
}

TEST_CASE("a move snaps to the same gap as between two others", "[layout]")
{
    // two boxes 30 wide at x = 0 and x = 50: a gap of 20 on the same row
    const Rect a{0, 0, 30, 30}, b{50, 0, 30, 30};
    const Rect moving{0, 0, 30, 30};
    // dropped to the right of b: at the same gap its left edge is at 80 + 20 = 100
    auto s = snap_move(moving, {98, 0}, {a, b}, 4);
    REQUIRE(near(s.delta.x, 2));
    // the gaps are shown for the rectangle in its place: 20 between b and it
    bool gap = false;
    for (const Gap &g : s.gaps)
        gap = gap || (g.horizontal && near(g.value, 20) && near(g.from, 80) && near(g.to, 100));
    REQUIRE(gap);
    // before a: the right edge at 0 - 20 = -20, so the left edge at -50
    s = snap_move(moving, {-47, 0}, {a, b}, 4);
    REQUIRE(near(s.delta.x, -3));
    // between a and b when there is room for it: a 10-wide box in the gap of 20 goes to the middle
    const Rect small{0, 0, 10, 30};
    s = snap_move(small, {34, 0}, {a, b}, 6);
    REQUIRE(near(s.delta.x, 1)); // 30 + (20 - 10) / 2 = 35
    // gaps on another row do not count
    const Rect lower{0, 100, 30, 30};
    s = snap_move(moving, {98, 0}, {lower, Rect{50, 100, 30, 30}}, 4);
    REQUIRE(
        near(s.delta.x, 0)); // 98 is not near an edge of those either (they are at 0, 30, 50, 80)
}

TEST_CASE("guides join every object that shares an edge or a centre", "[layout]")
{
    const Rect r{50, 50, 40, 20};
    const auto g = guides_of(r, {{50, 200, 10, 10}, {80, 0, 10, 10}, {300, 300, 5, 5}});
    // x = 50 (left to left) from y 50 to 210; x = 90 (right to right) from y 0 to 70
    bool left = false, right = false;
    for (const Guide &x : g) {
        if (x.vertical && near(x.at, 50) && near(x.from, 50) && near(x.to, 210))
            left = true;
        if (x.vertical && near(x.at, 90) && near(x.from, 0) && near(x.to, 70))
            right = true;
    }
    REQUIRE(left);
    REQUIRE(right);
    REQUIRE(guides_of(r, {}).empty());
    // a horizontal guide: the same top
    const auto h = guides_of(r, {{200, 50, 10, 7}});
    REQUIRE(h.size() == 1);
    REQUIRE(!h[0].vertical);
    REQUIRE(near(h[0].at, 50));
    REQUIRE(near(h[0].from, 50));
    REQUIRE(near(h[0].to, 210));
}

TEST_CASE("the gaps are the distances to the nearest neighbour in each direction", "[layout]")
{
    const Rect r{100, 100, 50, 30};
    const std::vector<Rect> others = {
        {0, 90, 60, 40},    // left: a gap of 40
        {10, 95, 20, 20},   // left, farther: not the nearest
        {200, 110, 30, 10}, // right: a gap of 50
        {120, 20, 40, 30},  // above: a gap of 50
        {110, 200, 20, 20}, // below: a gap of 70
        {400, 400, 10, 10}, // shares neither a row nor a column
        {160, 150, 10, 10}, // shares neither with r (diagonal)
    };
    const auto gaps = gaps_of(r, others);
    REQUIRE(gaps.size() == 4);
    const auto value = [&](bool horizontal, float from) {
        for (const Gap &g : gaps)
            if (g.horizontal == horizontal && near(g.from, from))
                return g.value;
        return -1.0f;
    };
    REQUIRE(near(value(true, 60), 40));   // left: from the right edge of the neighbour
    REQUIRE(near(value(true, 150), 50));  // right
    REQUIRE(near(value(false, 50), 50));  // above: from its bottom
    REQUIRE(near(value(false, 130), 70)); // below
    REQUIRE(gaps_of(r, {{500, 500, 5, 5}}).empty());
    // the segment lies in the middle of the overlap: the left neighbour spans y 90..130, r 100..130
    for (const Gap &g : gaps)
        if (g.horizontal && near(g.from, 60))
            REQUIRE(near(g.across, 115));
}

TEST_CASE("the size label is the width and the height, rounded, with a multiplication sign",
          "[layout]")
{
    REQUIRE(size_label({0, 0, 300, 28}) == "300 × 28");
    REQUIRE(size_label({0, 0, 69.6f, 70.4f}) == "70 × 70");
    REQUIRE(size_label({}) == "0 × 0");
}

TEST_CASE("a resize snaps the far edges to the others and the size to theirs", "[layout]")
{
    const std::vector<Rect> others{{200, 0, 80, 40}, {0, 100, 120, 60}};
    // the right edge near the left edge of the first (200): there
    Snap s = snap_resize({100, 0, 50, 30}, {98, 30}, others, 4);
    REQUIRE(s.delta.x == 2); // 100 + 100 = 200
    REQUIRE(
        std::ranges::any_of(s.guides, [](const Guide &g) { return g.vertical && g.at == 200; }));
    // the width near 120 (the second's): the same width, a dimension over both
    s = snap_resize({300, 200, 50, 30}, {118, 61}, others, 4);
    REQUIRE(s.delta.x == 2);
    REQUIRE(s.delta.y == -1); // the height of the second, 60
    REQUIRE(std::ranges::count_if(s.gaps, [](const Gap &g) { return g.horizontal; }) == 2);
    REQUIRE(std::ranges::count_if(s.gaps, [](const Gap &g) { return !g.horizontal; }) == 2);
    // far from everything: as it is
    s = snap_resize({500, 500, 50, 30}, {33, 17}, others, 4);
    REQUIRE(s.delta == Vec2{0, 0});
    REQUIRE(s.guides.empty());
}
