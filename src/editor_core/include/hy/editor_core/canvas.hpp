// The gestures of the patch canvas (06-editor §6): mouse and keys in, `Editor` commands out. No
// Qt: the view translates its events into these calls, the tests call them directly. A gesture in
// progress (`drag`) is public so that the view can draw it.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/layout_tools.hpp"
#include "hy/editor_core/video_view.hpp"
#include "hy/editor_core/widgets_model.hpp"

namespace hy::editor {

enum class Button { Left, Middle, Right };

struct Mods
{
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
};

enum class Key {
    Delete,
    Backspace,
    Enter,
    Escape,
    N,
    M,
    B,
    T,
    I,
    F,
    L,
    A,
    C,
    D,
    E,
    G,
    S,
    V,
    X,
    Y,
    Z,
    Up,
    Down,
    Left,
    Right
};

/// Ask the view to open the box editor (a line edit over the canvas): at a new place, or on an
/// existing node.
struct BoxEdit
{
    std::optional<NodeId> node; // nullopt: a new box at `patch_pos`
    Vec2 patch_pos;
    std::string initial;    // the text the editor starts with ("message " for a new message box)
    bool autopatch = false; // a new box from the keyboard: connected to the selected one
    /// A new box put into this connection: wired between its ends, the connection goes.
    std::optional<std::pair<PortRef, PortRef>> insert_into{};
};

struct Drag
{
    enum class Kind { None, Move, Connect, Resize, Rubber, Pan, Bend };
    Kind kind = Kind::None;
    Vec2 start;              // screen
    Vec2 now;                // screen
    PortRef from;            // Connect: the port the wire was started from (an outlet, or an inlet)
    NodeId node;             // Resize
    Vec2 base_size;          // Resize: the size when the gesture began, patch units
    Vec2 view_offset;        // Pan: the offset when the gesture began
    bool from_inlet = false; // Connect: the wire is pulled from an inlet towards an outlet
    PortRef bend_to = {}; // Bend: the inlet of the connection being reshaped (`from` is its outlet)
    /// Connect: one end of this connection was taken and is pulled elsewhere; let go on a port
    /// it is wired there instead, let go anywhere else it is removed.
    std::optional<std::pair<PortRef, PortRef>> rewire{};
};

/// The object a Max-style key creates under the mouse (`b` bang, `t` toggle, `c` note,
/// `i` integer box, `f` float box, `s` slider, `d` dial, `l` LED), or nullptr.
const char *max_key_object(Key k) noexcept;

/// One connection as it is drawn and hit: its route on the screen.
struct ConnLayout
{
    const Connection *conn = nullptr;
    std::vector<Vec2> path;
    Vec2 from, to;     // the two ends
    float frac = 0.5f; // where the horizontal run lies (after `Editor::bends`)
    bool fan = false;  // the outlet has more than one connection (the order marker is drawn)
};

/// The routes of all connections of the snapshot, with the form edited by hand. The nodes in
/// `moving` are shifted by `shift` (screen pixels) while they are dragged, and their connections
/// follow them.
std::vector<ConnLayout> layout_connections(const Editor &ed, const std::set<NodeId> &moving = {},
                                           Vec2 shift = {},
                                           std::optional<std::pair<NodeId, Rect>> resized = {});

class Canvas
{
public:
    explicit Canvas(Editor &editor)
        : ed_(&editor)
    {}

    Drag drag;
    /// While a group is dragged (M12-06): what it snaps to (guides of aligned edges and centres,
    /// equal gaps) within `snap_px` screen pixels. Switched off by `snapping = false`.
    bool snapping = true;
    static constexpr float snap_px = 4;
    const Snap &move_snap() const noexcept { return move_snap_; }
    /// The guides and equal sizes of a resize in flight (owner, 2026-12-04).
    const Snap &resize_snap() const noexcept { return resize_snap_; }
    /// Set when the view should show a box editor; the view answers with `commit_box_edit` or
    /// `cancel_box_edit`.
    std::optional<BoxEdit> box_edit;
    /// The connection whose route passes near `pos` (screen), if any.
    std::optional<std::pair<PortRef, PortRef>> connection_at(Vec2 pos) const;
    /// Set when the view should show a number editor over a `number` widget (double click in run
    /// mode); the answer is `commit_number_edit`.
    std::optional<NodeId> number_edit;
    void commit_number_edit(const std::string &text);
    /// Set by a click on a `menu` in run mode: the view opens the list of its items and resets
    /// this.
    std::optional<NodeId> choice_open;
    /// Set when the view should edit a `note` in place (double click on it in edit mode); the
    /// answer is `commit_note_edit` with the Markdown, or `cancel_note_edit`.
    std::optional<NodeId> note_edit;
    void commit_note_edit(const std::string &markdown);
    void cancel_note_edit() { note_edit.reset(); }
    /// The port under the mouse, for the highlight and the tooltip.
    std::optional<PortRef2> hover;

    /// The `video` widgets in run mode (06 §7, X-16): the view holds `space` while Space is down
    /// (Space + drag pans like the middle button). Zoom and pan are local; the node gets the
    /// visible region (`view`, ≤ 15/s) and the pixel under the pointer (`probe`, ≤ 30/s). What
    /// throttling holds back goes out with `flush_video` (the view calls it on a timer while
    /// `video_pending`).
    bool space = false;
    std::map<NodeId, VideoView> videos;
    /// The overlay to draw widget `id` with (its view, the pointer, the ROI being drawn).
    VideoOverlay video_overlay(NodeId id) const;
    void flush_video();
    bool video_pending() const noexcept { return pending_view_ || pending_probe_; }
    /// The clock of the throttling (tests replace it).
    std::function<Throttle::Clock::time_point()> clock = [] { return Throttle::Clock::now(); };

    void press(Vec2 pos, Button button, Mods mods = {}, bool double_click = false);
    void move(Vec2 pos);
    void release(Vec2 pos, Button button);
    /// `delta` in screen pixels (a wheel step is 40 px per line).
    void wheel(Vec2 pos, Vec2 delta, Mods mods = {});
    /// Returns whether the key was used. `cursor` is the pointer position (screen).
    bool key(Key key, Mods mods, Vec2 cursor);

    /// The box editor was accepted: a new box (`CreateNode`) or a changed text (`SetText`); an
    /// empty text cancels.
    void commit_box_edit(const std::string &text);
    void cancel_box_edit() { box_edit.reset(); }

    /// The patch-unit offset of the nodes being moved by the gesture in progress (snapped).
    Vec2 move_offset() const;
    /// While a widget is resized: it and its rectangle on the screen as it is drawn now (the size
    /// goes to the engine on release).
    std::optional<std::pair<NodeId, Rect>> resizing() const;
    /// The 7x7 resize handle of the only selected widget, in screen coordinates.
    std::optional<Rect> resize_handle() const;

private:
    /// Starts a widget gesture under `pos` (run mode, or any mode for operating widgets).
    bool begin_widget_gesture(Vec2 pos, bool double_click);

    /// The raw offset of a Move drag in patch units, then snapped to the others (M12-06).
    Vec2 snapped_offset(const Drag &d, Snap *out) const;

    /// The `video` widget under `pos` that can be operated (run mode), with its frame size.
    const protocol::NodeView *video_at(Vec2 pos, std::pair<double, double> *size) const;
    bool video_press(Vec2 pos, Button button);
    bool video_move(Vec2 pos);
    bool video_release(Vec2 pos, Button button);
    bool video_wheel(Vec2 pos, Vec2 delta, Mods mods);
    void queue_view(NodeId id, std::pair<double, double> size);
    void queue_probe(NodeId id, Vec2 at);

    struct VideoDrag
    {
        NodeId node;
        bool pan = false; // otherwise a ROI
        Vec2 last;        // pan: the previous pointer position
        Vec2 a, b;        // ROI: the corners in frame pixels
        std::pair<double, double> size;
    };
    std::optional<VideoDrag> video_drag_;
    std::optional<NodeId> video_hover_;
    Vec2 video_cursor_;
    Throttle view_throttle_{15}, probe_throttle_{30};
    std::optional<std::pair<NodeId, Value>> pending_view_, pending_probe_;

    Editor *ed_;
    std::optional<WidgetGesture> gesture_;
    NodeId gesture_node_;
    Snap move_snap_;
    Snap resize_snap_;
    /// The size a Resize drag gives, patch units, snapped (whole units, never under the smallest
    /// side); `out` gets the guides.
    Vec2 resized_size(Snap *out) const;
};

} // namespace hy::editor
