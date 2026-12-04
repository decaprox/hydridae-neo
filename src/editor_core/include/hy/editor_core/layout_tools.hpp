// Alignment, guides, distances and sizes (06-editor §6; M12-06): pure functions on rectangles, for
// the patch (nodes, in patch units) and for the panel (widgets and notes, in panel units). No Qt.
#pragma once

#include <string>
#include <vector>

#include "hy/editor_core/geometry.hpp"

namespace hy::editor {

enum class Align { Left, HCenter, Right, Top, VMiddle, Bottom };
enum class Distribute { Horizontal, Vertical };

/// The smallest rectangle holding all of `rects` (empty input: zero).
Rect bounds_of(const std::vector<Rect> &rects);

/// The rectangles after aligning them to the selection: the left, right, top or bottom edge of the
/// group, or the centre of its bounding box. The order is kept, sizes do not change.
std::vector<Rect> align_rects(const std::vector<Rect> &rects, Align how);

/// The rectangles after distributing three or more: the outermost keep their places, the others
/// move so that the gaps between neighbours (in the order of their position) are equal. Fewer than
/// three come back as they were. The order of the input is kept.
std::vector<Rect> distribute_rects(const std::vector<Rect> &rects, Distribute how);

/// A guide line through aligned edges or centres: `x = at` when `vertical`, else `y = at`; it
/// runs from `from` to `to` along the other axis.
struct Guide
{
    bool vertical = true;
    float at = 0, from = 0, to = 0;
    friend bool operator==(const Guide &, const Guide &) = default;
};

/// A distance between two objects: a segment with ticks at its ends. `horizontal`: it runs along x
/// from `from` to `to` at height `across`; else along y at `x = across`. `value` is `to - from`.
struct Gap
{
    bool horizontal = true;
    float from = 0, to = 0, across = 0;
    float value = 0;
    friend bool operator==(const Gap &, const Gap &) = default;
};

/// What a move of a group came to: the correction to add to the raw offset, the guides of what it
/// is aligned with, and the gaps that are equal (to show the spacing that was matched).
struct Snap
{
    Vec2 delta{0, 0};
    std::vector<Guide> guides;
    std::vector<Gap> gaps;
};

/// Moves the group `moving` (its bounding box) by `raw` and snaps it: its left, centre and right
/// (top, middle, bottom) to those of `others`, and to equal gaps between objects, whichever is
/// nearest on each axis within `threshold` (the same units as the rectangles). `delta` is the
/// correction to add to `raw`; the guides and gaps are for the rectangle in its final place.
Snap snap_move(const Rect &moving, Vec2 raw, const std::vector<Rect> &others, float threshold);

/// A resize by the lower right corner (owner, 2026-12-04): `r` keeps its top left and gets the
/// size `raw`, snapped — its right edge (bottom edge) to the edges and centres of `others`, or its
/// width (height) to theirs, whichever is nearest within `threshold`. `delta` is the correction to
/// add to `raw`; the guides are those of the edges it shares, the gaps mark the objects of the same
/// width (height) and the rectangle itself, a dimension over each.
Snap snap_resize(const Rect &r, Vec2 raw, const std::vector<Rect> &others, float threshold);

/// The guides of a rectangle in its place: every edge or centre it shares (within 0.01) with an
/// object of `others`, one line for each coordinate, running over all the objects it joins.
std::vector<Guide> guides_of(const Rect &r, const std::vector<Rect> &others);

/// The gaps to the nearest neighbour in each of the four directions, among the objects that
/// overlap `r` on the other axis; none where there is no neighbour.
std::vector<Gap> gaps_of(const Rect &r, const std::vector<Rect> &others);

/// "300 × 28": the size of a rectangle rounded to whole units, with the multiplication sign.
std::string size_label(const Rect &r);

} // namespace hy::editor
