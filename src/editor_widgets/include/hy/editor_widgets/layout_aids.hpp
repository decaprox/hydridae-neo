// What the canvas and the panel draw for alignment (06-editor §6; M12-06, M13-06): thin solid
// guides through aligned edges and centres, and the distances to the neighbours as dimension lines.
// Drawn in screen coordinates: `AidsMap` turns the units of the patch or of the panel into pixels.
#pragma once

#include <QPainter>

#include "hy/editor_core/layout_tools.hpp"
#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

struct AidsMap
{
    double zoom = 1;
    double ox = 0, oy = 0; // where the unit point (0, 0) is on the screen
    QPointF at(double x, double y) const { return {ox + x * zoom, oy + y * zoom}; }
    QRectF rect(const editor::Rect &r) const
    {
        return {ox + static_cast<double>(r.x) * zoom, oy + static_cast<double>(r.y) * zoom,
                static_cast<double>(r.w) * zoom, static_cast<double>(r.h) * zoom};
    }
};

/// Solid thin lines in the colour `guide`, a little longer than the objects they join.
void draw_guides(QPainter &p, const AidsMap &m, const editor::Look &look,
                 const std::vector<editor::Guide> &guides);
/// Each gap as a dimension line in the colour `guide`, with its value in units.
void draw_gaps(QPainter &p, const AidsMap &m, const editor::Look &look,
               const std::vector<editor::Gap> &gaps);

} // namespace hy::editor_widgets
