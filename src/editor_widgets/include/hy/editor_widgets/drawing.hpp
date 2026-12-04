// The drawing language of the editor (M13-00 §4.12): the primitives every view paints with. Three
// widths of line (`editor::line_thin/normal/heavy`, screen pixels), dimension lines instead of
// selection frames, trays and tables instead of boxes, hatching around the panel sheet, hops where
// wires cross. No dashes, no shadows.
#pragma once

#include <vector>

#include <QColor>
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QRectF>
#include <QString>

#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/look.hpp"
#include "hy/editor_core/math_layout.hpp"

namespace hy::editor_widgets {

/// The step of the hatching around the panel sheet, screen pixels.
inline constexpr double hatch_step = 8;

/// The font of the numbers on dimension lines: monospace, 11 px.
QFont dimension_font();

/// A dimension line in `ink`: the thin line, its arrows and ticks, and `text` beside it with a
/// halo of 3 px in the colour of what is under it.
void draw_dimension(QPainter &p, const editor::DimensionLine &d, const QColor &ink,
                    const QColor &halo, const QString &text);

/// The dimensions of a selected object, in the colour of the selection: its width under `screen`
/// and its height to the right, labelled with `units` (patch units or panel pixels). The object
/// itself is not touched. At an edge of `view` a line goes to the other side.
void draw_object_dimensions(QPainter &p, const editor::Look &look, const QRectF &screen,
                            const QRectF &view, const QSizeF &units,
                            float below = editor::dim_offset, float beside = editor::dim_offset);

/// A tray (menu button, switch, alignment and format bars): the fill of a window (`lit`: the
/// hover fill), a heavy rule on top, a thin one at the bottom, no sides.
/// The sign of a `py` box in `square`: two overlapping blocks with an eye each (the two snakes),
/// monochrome — `ink` (the text's) on `paper` (the box's).
void draw_python_sign(QPainter &p, const QRectF &square, const QColor &ink, const QColor &paper);

void draw_tray(QPainter &p, const QRectF &r, const editor::Look &look, bool lit = false);

/// The two heavy rules of a window that is a table: top and bottom, no sides.
void draw_table_rules(QPainter &p, const QRectF &r, const editor::Look &look);

/// 45 degree lines in the hover colour over `outer` except `sheet`.
void draw_hatching(QPainter &p, const QRectF &outer, const QRectF &sheet, const editor::Look &look);

/// The path of a wire: the corners of `route`, with a half circle (convex upwards) at every hop.
QPainterPath wire_path(const std::vector<editor::Vec2> &route, const std::vector<editor::Hop> &hops,
                       float radius = editor::hop_radius);

/// A typeset formula (editor::MathLayout) with its top left at `origin`, `em` pixels to the em:
/// a serif face (Latin Modern if installed), each run centred in its cell, brackets as strokes.
void draw_math(QPainter &p, const editor::MathLayout &m, QPointF origin, double em,
               const QColor &ink);

} // namespace hy::editor_widgets
