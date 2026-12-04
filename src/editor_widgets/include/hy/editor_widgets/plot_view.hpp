// Zoom and pan of the line plots (`chart`, `plot`, `xy`) as in matplotlib (X-37; owner,
// 2026-12-04): the wheel zooms about the pointer (Ctrl: only the time/x axis, Shift: only y), a
// drag with the left button pans, a double click goes back to following the data. Where the user
// looks is kept per node, for the patch and the panel alike; nothing goes to the engine. The menu
// (right button) resets the view and saves a chart's data as CSV, with or without timestamps.
#pragma once

#include <optional>

#include <QPointF>
#include <QRectF>

#include "hy/client/session.hpp"

class QWidget;
class QPoint;

namespace hy::editor_widgets {

struct PlotRange
{
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
};

/// The widgets these gestures are for.
bool is_plot(const protocol::NodeView &n);
/// The range the user chose for a plot; nullopt: it follows its data.
std::optional<PlotRange> plot_range(NodeId node);
void set_plot_range(NodeId node, std::optional<PlotRange> range);

/// Where a plot was last drawn and what it showed (the drawing notes it; the gestures read it).
struct PlotFrame
{
    QRectF plot;     // the area inside the axes, in the view's pixels
    PlotRange shown; // the ranges on the axes
};
void note_plot_frame(NodeId node, const PlotFrame &frame);
std::optional<PlotFrame> plot_frame(NodeId node);

/// The range after a wheel turn of `steps` (positive: in) about `at`.
PlotRange zoomed(const PlotFrame &f, QPointF at, double steps, bool x, bool y);
/// The range after a drag by `by` pixels from `start`.
PlotRange panned(const PlotFrame &f, const PlotRange &start, QPointF by);

/// The gestures of one view.
class PlotGestures
{
public:
    /// True when the wheel was over a plot that was drawn: it zoomed.
    bool wheel(NodeId node, QPointF pos, double steps, bool ctrl, bool shift);
    /// A press of the left button on a plot: a pan starts.
    void press(NodeId node, QPointF pos);
    /// True while a pan goes on (the view repaints).
    bool move(QPointF pos);
    bool release();
    bool active() const noexcept { return node_.has_value(); }

private:
    std::optional<NodeId> node_;
    QPointF from_;
    PlotRange start_{};
};

/// The menu of a plot at `global`: Reset view; for a chart, Save data as CSV… with or without
/// timestamps (asked of the engine: every point, not those on the screen).
void plot_menu(QWidget *parent, const QPoint &global, const protocol::NodeView &n,
               client::Session &session);

} // namespace hy::editor_widgets
