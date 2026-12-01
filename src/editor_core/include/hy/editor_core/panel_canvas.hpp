// The front panel's gestures (06-editor §11): widgets at their panel positions, operated like in
// run mode; in Arrange mode (editor only) they are dragged and resized with `SetPanel`. Qt-free.
#pragma once

#include <optional>
#include <vector>

#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/widgets_model.hpp"

namespace hy::editor {

inline constexpr float panel_margin = 10;

class PanelCanvas
{
public:
    explicit PanelCanvas(Editor &editor)
        : ed_(&editor)
    {}

    /// Arrange mode: drag and resize widgets (only with the edit lock).
    bool arrange = false;
    std::optional<NodeId> selected;
    /// Set by a double click on a `number` (a number editor over it).
    std::optional<NodeId> number_edit;
    Vec2 pan{0, 0};

    /// The nodes that are on the panel, in id order.
    std::vector<const protocol::NodeView *> panel_nodes() const;
    /// The widget under the point (the topmost), or nullptr.
    const protocol::NodeView *widget_at(Vec2 pos) const { return hit(pos); }
    /// A widget's rectangle on the window (the panel's own coordinates plus margin and pan).
    Rect rect_of(const protocol::NodeView &n) const;
    /// The size the panel window needs to show everything (06 §11: `panel.size` of the document,
    /// else the bounding box plus margins).
    Vec2 content_size() const;

    void press(Vec2 pos, bool left, bool double_click = false);
    void move(Vec2 pos, bool shift = false);
    void release(Vec2 pos);
    void commit_number_edit(const std::string &text);

    /// Arrange: put a widget on the panel (below everything) / take it off.
    bool put_on_panel(NodeId id);
    bool remove_from_panel(NodeId id);
    /// Arrange: create a widget of the kind and put it on the panel at once (the new node is
    /// placed when the engine's answer arrives).
    bool new_widget(const std::string &kind);

    struct Drag
    {
        enum class Kind { None, Move, Resize, Pan } kind = Kind::None;
        Vec2 start;
        Vec2 now;
        Vec2 base_pos, base_size;
        NodeId node;
    } drag;
    /// The rectangle of the widget being dragged or resized, with the gesture applied.
    std::optional<Rect> live_rect(const protocol::NodeView &n) const;

private:
    const protocol::NodeView *hit(Vec2 pos) const;
    Editor *ed_;
    std::optional<WidgetGesture> gesture_;
    NodeId gesture_node_;
};

} // namespace hy::editor
