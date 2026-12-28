// The front panel's gestures (06-editor §11): widgets at their panel positions, operated like in
// run mode; in Arrange mode (editor only) they are dragged and resized with `SetPanel`. The sheet
// of the panel is fitted into the view (`fit`), the wheel zooms, the left button pans. Qt-free.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/layout_tools.hpp"
#include "hy/editor_core/widgets_model.hpp"

namespace hy::editor {

inline constexpr float panel_margin = 10;
/// The sheet is never smaller than this, in panel units (the protocol does not carry the document's
/// `PanelSettings`, so the sheet is the widgets' bounding box, at least this big).
inline constexpr float min_sheet_w = 600, min_sheet_h = 400;
/// The step of the dot grid of Arrange, in panel units.
inline constexpr float panel_grid = 20;
/// A note on the panel: the width it gets, the height of one line, the least width (panel units).
inline constexpr float note_width = 300, note_line_height = 31, note_min_width = 40;

/// A widget of the patch for the "Widgets" window (M12-04).
struct WidgetRow
{
    NodeId id;
    std::string kind;  // `knob`, `chart`…
    std::string text;  // the text of the box: `knob`, `chart 2`
    std::string label; // `@label`, or empty
    bool on_panel = false;
    friend bool operator==(const WidgetRow &, const WidgetRow &) = default;
};

class PanelCanvas
{
public:
    explicit PanelCanvas(Editor &editor)
        : ed_(&editor)
    {}

    /// Arrange mode: drag and resize widgets (only with the edit lock).
    bool arrange = false;
    /// Presenting: no margins around the sheet, nothing but the widgets.
    bool present = false;
    std::optional<NodeId> selected;
    /// Set by a double click on a `number` (a number editor over it).
    std::optional<NodeId> number_edit;
    /// Set by a click on a `menu`: the view opens the list of its items and resets this.
    std::optional<NodeId> choice_open;
    Vec2 pan{0, 0};
    /// Screen pixels per panel unit, and where the corner of the sheet lies on the screen (before
    /// `pan`). Without `fit` they are 1 and (margin, margin): the coordinates of the old window.
    float zoom = 1;
    Vec2 origin{panel_margin, panel_margin};
    /// The user's zoom (the wheel); 1 is one panel pixel to one screen pixel.
    float user_zoom = 1;

    /// The sheet in panel units: the whole view (owner, 2026-12-03), larger where widgets lie
    /// beyond it (plus a margin); 600 x 400 before the first `fit`.
    Vec2 sheet_size() const;
    /// The view of `view` pixels: the sheet fills it at 1:1 from its top left corner (`margin` is
    /// no longer used: no rulers); applies `user_zoom`.
    void fit(Vec2 view, float margin);
    /// The wheel: zooms by `factor` around a point of the screen, which stays where it is.
    void zoom_at(Vec2 screen, float factor);
    Vec2 to_panel(Vec2 screen) const;
    Vec2 to_screen(Vec2 panel) const;
    /// The widgets of the patch (not the notes) for the "Widgets" window, in id order.
    std::vector<WidgetRow> widget_rows() const;

    /// The nodes that are on the panel, in id order; the notes first: they lie under the others.
    std::vector<const protocol::NodeView *> panel_nodes() const;
    /// The widget under the point (the topmost), or nullptr.
    const protocol::NodeView *widget_at(Vec2 pos) const { return hit(pos); }
    /// A widget's rectangle on the screen (its panel coordinates scaled, plus origin and pan).
    Rect rect_of(const protocol::NodeView &n) const;
    /// The size the panel window needs to show everything (06 §11: `panel.size` of the document,
    /// else the bounding box plus margins).
    Vec2 content_size() const;

    /// `shift`: adds the widget to the selection or takes it out (M12-06); a group is dragged and
    /// aligned together.
    void press(Vec2 pos, bool left, bool double_click = false, bool shift = false);
    void move(Vec2 pos, bool shift = false);
    void release(Vec2 pos);
    void commit_number_edit(const std::string &text);
    /// Arrange: selects everything on the panel, and nothing of the patch that is not on it.
    void select_all();

    /// Arrange: put a widget on the panel (below everything) / take it off.
    bool put_on_panel(NodeId id);
    bool remove_from_panel(NodeId id);

    // ------------------------------------------------------------- alignment (M12-06)
    /// The selected nodes that are on the panel, in the order of `panel_nodes()`, and their
    /// rectangles in panel units; the rectangles of the other objects of the panel.
    std::vector<const protocol::NodeView *> selected_nodes() const;
    std::vector<Rect> selected_rects() const;
    std::vector<Rect> other_rects() const;
    /// Aligns two or more selected objects, or spreads three or more evenly: one `SetPanels` (one
    /// step of undo, X-27); to an engine that does not know it, a `SetPanel` for each object.
    bool align_selection(Align how);
    bool distribute_selection(Distribute how);
    /// While a group is dragged: what it snaps to (see `Canvas`), in panel units.
    bool snapping = true;
    static constexpr float snap_px = 4;
    const Snap &move_snap() const noexcept { return move_snap_; }

    // ------------------------------------------------------------- notes (M12-05)
    /// The note being written in place: the view opens the editor over it. The answer is
    /// `commit_note_edit` with the Markdown and the height of the text, or `cancel_note_edit`.
    std::optional<NodeId> note_edit;
    void commit_note_edit(const std::string &markdown, float height);
    void cancel_note_edit() { note_edit.reset(); }
    /// A new note at a point of the screen (a double click on the sheet in Arrange): a node `note`
    /// is made in the patch, below everything, put on the panel at the grid point, and opened for
    /// writing. Or at the free place under the other objects (the Note button of Widgets).
    bool new_note_at(Vec2 screen);
    bool new_note_free();
    /// Takes the note the engine has just created for the user (the view calls it on every
    /// refresh).
    void poll();
    /// `@tone` of a note: `text`, `weak` or `dim`.
    bool set_note_tone(NodeId id, const std::string &tone);
    /// The size of the first line of a note (0..3 for S M L XL), for a note not being written.
    bool set_note_size(NodeId id, int size);
    /// The bin of the format bar: the node goes (undo brings it back).
    bool delete_node(NodeId id);
    /// Notes whose height must follow their text: the view measures them and sends `SetPanel`.
    /// A request waits for what it was made for to reach the snapshot: the new text of a note
    /// whose size was chosen (`fit_text`), the new width of a note resized (`fit_width`).
    std::set<NodeId> fit_requests;
    std::map<NodeId, std::string> fit_text;
    std::map<NodeId, float> fit_width;
    /// The side markers of a selected note, which change its width.
    Rect note_marker(const protocol::NodeView &n, bool left) const;
    static bool is_note(const protocol::NodeView &n) { return n.widget && *n.widget == "note"; }

    struct Drag
    {
        enum class Kind {
            None,
            Move,
            Resize,
            Pan,
            WidthLeft,
            WidthRight,
            Rubber
        } kind = Kind::None;
        Vec2 start;
        Vec2 now;
        Vec2 base_pos, base_size;
        NodeId node;
    } drag;
    /// The rectangle of the widget being dragged or resized, with the gesture applied.
    std::optional<Rect> live_rect(const protocol::NodeView &n) const;

private:
    const protocol::NodeView *hit(Vec2 pos) const;
    /// `selected` follows the selection: the topmost of the selected objects.
    void sync_selected();
    /// The place in the patch of a note made on the panel: where the patch view shows it.
    Vec2 note_place_in_patch() const;
    /// The objects a Move drag carries: the selected group, or the one that was grabbed.
    std::vector<const protocol::NodeView *> moving_nodes() const;
    /// The offset of a Move drag in panel units, snapped (see `Canvas::snapped_offset`).
    Vec2 snapped_offset(const Drag &d, Snap *out) const;
    Snap move_snap_; // a resize's too
    /// The size a Resize drag gives, panel units, snapped; `out` gets the guides.
    Vec2 resized_size(Snap *out) const;
    Editor *ed_;
    Vec2 view_{0, 0};
    float margin_ = 0;
    std::optional<WidgetGesture> gesture_;
    NodeId gesture_node_;
};

} // namespace hy::editor
