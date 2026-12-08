// Zoom and pan of the line plots (`chart`, `plot`, `xy`) as in matplotlib (X-37; owner,
// 2026-12-04): a mouse wheel zooms about the pointer (Ctrl: only the time/x axis, Shift: only y),
// two fingers on a touchpad pan and a pinch zooms, a drag with the left button frames the part to
// look at closer, the middle button goes back to following the data. Where the user looks is
// kept per node, for the patch and the panel alike; nothing goes to the engine. The menu (right
// button) resets the view and saves a chart's data as CSV, with or without timestamps.
#pragma once

#include <optional>

#include <QPointF>
#include <QRectF>

#include "hy/client/session.hpp"
#include "hy/editor_core/look.hpp"

class QWidget;
class QPoint;
class QPaintDevice;

namespace hy::editor_widgets {

struct PlotRange
{
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
};

/// How many lines a `textlog` (or a `table`) is scrolled up from its newest (0: it follows what
/// comes); the wheel over it in run mode and on the panel moves it (owner, 2026-12-04).
int text_scroll(NodeId node);
void scroll_text(NodeId node, int lines);
/// No further up than `most` lines (the drawing says how many there are to scroll).
void limit_text_scroll(NodeId node, int most);
bool is_text_list(const protocol::NodeView &n);

/// The widgets these gestures are for.
bool is_plot(const protocol::NodeView &n);
/// The range the user chose for a plot; nullopt: it follows its data.
std::optional<PlotRange> plot_range(NodeId node);
void set_plot_range(NodeId node, std::optional<PlotRange> range);

/// Where a plot was last drawn on a surface (a view, the large window) and what it showed (the
/// drawing notes it; the gestures of that surface read it).
struct PlotFrame
{
    QRectF plot;     // the area inside the axes, in the view's pixels
    PlotRange shown; // the ranges on the axes
};
void note_plot_frame(NodeId node, const QPaintDevice *surface, const PlotFrame &frame);
std::optional<PlotFrame> plot_frame(NodeId node, const QPaintDevice *surface);
/// The frame being drawn with the left button over a plot on a surface (the drawing shows it).
std::optional<QRectF> plot_band(NodeId node, const QPaintDevice *surface);

/// The range after a wheel turn of `steps` (positive: in) about `at`.
PlotRange zoomed(const PlotFrame &f, QPointF at, double steps, bool x, bool y);
/// The range after a drag by `by` pixels from `start`.
PlotRange panned(const PlotFrame &f, const PlotRange &start, QPointF by);
/// The range inside `band` (pixels of the view); a band thinner than 6 px on a side keeps that
/// axis as it was.
PlotRange framed(const PlotFrame &f, const QRectF &band);

/// The gestures of one view (`surface`: the widget it paints on).
class PlotGestures
{
public:
    explicit PlotGestures(const QPaintDevice *surface)
        : surface_(surface)
    {}
    /// True when the wheel was over a plot that was drawn: it zoomed.
    bool wheel(NodeId node, QPointF pos, double steps, bool ctrl, bool shift);
    /// Two fingers on a touchpad moved by `by` pixels over a plot: it pans.
    bool scroll(NodeId node, QPointF pos, QPointF by);
    /// A pinch by `factor` (0.1: 10 % closer) about `pos`.
    bool pinch(NodeId node, QPointF pos, double factor);
    /// A press of the left button on a plot: a frame starts.
    void press(NodeId node, QPointF pos);
    /// True while a frame is drawn (the view repaints).
    bool move(QPointF pos);
    /// The frame ends: the plot shows what is inside.
    bool release();
    bool active() const noexcept { return node_.has_value(); }

private:
    const QPaintDevice *surface_;
    std::optional<NodeId> node_;
    QPointF from_;
};

/// A plot large (owner, 2026-12-04): a double click on it in run mode opens it over the window
/// it is in, over a dimmed backdrop, with the same gestures and menu, and the data live; Esc or a
/// click outside closes it.
void open_plot_window(QWidget *over, client::Session &session, NodeId node,
                      const editor::Look &look);
/// The large plot open over `window`, if any (for the tests).
QWidget *plot_window_of(QWidget *window);

/// The menu of a plot at `global`: Reset view; for a chart, Save data as CSV… with or without
/// timestamps (asked of the engine: every point, not those on the screen).
void plot_menu(QWidget *parent, const QPoint &global, const protocol::NodeView &n,
               client::Session &session, const editor::Look &look);

} // namespace hy::editor_widgets
