// The client side of the `video` widget (06 §7, X-16): zoom [1, 32] from the fitted frame with the
// point under the cursor kept, panning, the region sent to the node (`view`, ≤ 15/s), the pixel
// inspector (`probe`, ≤ 30/s) and its label. Qt-free.
#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "hy/core/value.hpp"
#include "hy/editor_core/geometry.hpp"

namespace hy::editor {

/// A rectangle in frame pixels (fractional while zooming).
struct FrameRect
{
    double x = 0, y = 0, w = 0, h = 0;
};

struct VideoView
{
    double zoom = 1;         // [1, 32]
    double cx = -1, cy = -1; // the centre of the visible region, frame pixels; < 0: the frame's

    /// Where a frame of `fw`×`fh` lies in `widget`, keeping its proportions (zoom 1).
    static Rect fit(Rect widget, double fw, double fh);
    /// The visible region of the frame.
    FrameRect visible(double fw, double fh) const;
    /// The frame pixel under a screen point; nullopt outside the frame.
    std::optional<Vec2> to_frame(Vec2 screen, Rect widget, double fw, double fh) const;
    /// Zooms by `factor` keeping the frame point under `screen` where it is.
    void zoom_at(Vec2 screen, double factor, Rect widget, double fw, double fh);
    /// Moves the region with the pointer (`delta` in screen pixels).
    void pan(Vec2 delta, Rect widget, double fw, double fh);
    /// The integer region `[x y w h]` to send as `view` (whole frame at zoom 1).
    Value view_value(double fw, double fh) const;

private:
    void centre_at(double x, double y, double fw, double fh);
};

/// At most `per_second` events; what is refused is kept to send later.
class Throttle
{
public:
    using Clock = std::chrono::steady_clock;
    explicit Throttle(double per_second)
        : interval_(std::chrono::duration_cast<Clock::duration>(
              std::chrono::duration<double>(1.0 / per_second)))
    {}
    bool allow(Clock::time_point now)
    {
        if (last_ && now - *last_ < interval_)
            return false;
        last_ = now;
        return true;
    }

private:
    Clock::duration interval_;
    std::optional<Clock::time_point> last_;
};

/// What the canvas adds to the drawing of a `video` widget: the local view, the pointer for the
/// inspector label, the rectangle being drawn (frame pixels).
struct VideoOverlay
{
    VideoView view;
    std::optional<Vec2> cursor;
    std::optional<FrameRect> roi;
};

/// `x y · B G R` (or `x y · Y`) from the `probe` of the widget state; empty without one.
std::string probe_label(const Value &state);
/// The frame size from the widget state (`w`, `h`).
std::optional<std::pair<double, double>> frame_size(const Value &state);

} // namespace hy::editor
