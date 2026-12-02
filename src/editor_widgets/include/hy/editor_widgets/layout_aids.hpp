// What the canvas and the panel draw for alignment (06-editor §6; M12-06): the dashed guides
// through aligned edges and centres, the distances to the neighbours with their values, a dashed
// frame around a group, and the chip with the size of the selection. Drawn in screen coordinates:
// `AidsMap` turns the units of the patch or of the panel into pixels.
#pragma once

#include <QPainter>
#include <QString>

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

/// Dashed lines in the colour `guide`, a little longer than the objects they join.
void draw_guides(QPainter &p, const AidsMap &m, const editor::Look &look,
                 const std::vector<editor::Guide> &guides);
/// Each gap as a segment with a tick at each end and its value in a label over the canvas colour.
void draw_gaps(QPainter &p, const AidsMap &m, const editor::Look &look,
               const std::vector<editor::Gap> &gaps);
/// A dashed frame around a group, 3 px outside.
void draw_group_frame(QPainter &p, const editor::Look &look, const QRectF &screen);
/// The chip "300 × 28": a filled plate in the colour of the selection, the text in the colour of
/// the canvas, to the right of `screen`, kept inside `view`.
void draw_size_chip(QPainter &p, const editor::Look &look, const QRectF &screen,
                    const QString &text, const QRectF &view);

} // namespace hy::editor_widgets
