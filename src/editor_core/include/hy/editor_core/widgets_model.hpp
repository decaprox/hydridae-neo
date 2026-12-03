// The model of the widgets (06-editor §7): ranges and number formatting, colours, and the gestures
// that turn mouse movements into the values sent to the engine. No drawing, no Qt.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/look.hpp"

namespace hy::editor {

using Attrs = std::map<std::string, Value>;

/// `(min, max)` from `@min`/`@max` or the defaults; `max <= min` becomes `(min, min + 1)`.
std::pair<double, double> widget_range(const Attrs &attrs, double dflt_lo, double dflt_hi);

/// `@decimals` (0..12), else 0 with `@int`, else 3.
int widget_decimals(const Attrs &attrs);

/// `printf("%.*f")` then a space and the unit, if there is one.
std::string fmt_num(double v, int decimals, const std::string &unit);

/// `@unit` as text ("" if absent).
std::string widget_unit(const Attrs &attrs);

/// `@color`: red, green, blue, yellow, orange, white (symbols or strings) or `#rrggbb`; `dflt`
/// when absent or unknown.
Rgba widget_color(const Attrs &attrs, Rgba dflt);

// ----------------------------------------------------------------- notes (M12-05)

/// The Markdown of a note: `@text`, else the arguments joined by spaces.
std::string note_markdown(const protocol::NodeView &n);
/// What a list shows for a note: its first non-empty line without the heading marks.
std::string note_title(const protocol::NodeView &n);
/// `@tone`: `text` (the default), `weak` or `dim`; anything else is `text`.
std::string note_tone(const protocol::NodeView &n);
/// The sizes of the format bar of a note: S M L XL are a paragraph, `###`, `##`, `#`.
inline constexpr int note_size_count = 4;
/// The heading level (0 = a paragraph, 1…3) a size stands for, and back (levels above 3 count as
/// XL).
int note_level_of_size(int size) noexcept;
int note_size_of_level(int level) noexcept;
/// The heading level of the first line of a Markdown text (0 = a paragraph).
int note_heading_level(const std::string &markdown);
/// The same text with its first line made a heading of `level` (0 = a paragraph).
std::string note_with_heading(const std::string &markdown, int level);

/// Widgets whose value is typed in a field over them: `number` (double click in run mode) and
/// `textedit` (a click). Enter sends what `typed_value` makes of the text, Esc and a click
/// elsewhere leave the value as it was.
bool typed_widget(std::string_view kind, bool double_click) noexcept;
/// The text the field starts with: the current value.
std::string typed_text(std::string_view kind, const Value *state);
/// The value for the text typed (nullopt: not a number for `number`).
std::optional<Value> typed_value(std::string_view kind, const std::string &text);

/// Kinds whose gestures produce values: button toggle number slider knob radio video.
bool mouse_driven(std::string_view kind) noexcept;

/// One mouse gesture on a widget. `rect` is the widget on the screen, `zoom` the canvas zoom,
/// `state` the engine's current value of the widget. Each step returns the value to send, if any.
class WidgetGesture
{
public:
    WidgetGesture(std::string kind, Rect rect, float zoom, Attrs attrs, std::size_t items,
                  Value state, Vec2 press_pos);

    /// A slider answers at once.
    std::optional<Value> on_press();
    std::optional<Value> on_move(Vec2 pos, bool shift);
    /// `inside`: the release is inside the widget.
    std::optional<Value> on_release(Vec2 pos);

    /// Whether the pointer moved far enough to count as a drag (> 3 px).
    bool dragged() const noexcept { return dragged_; }

private:
    std::optional<Value> slider(Vec2 pos) const;

    std::string kind_;
    Rect rect_;
    float zoom_;
    Attrs attrs_;
    std::size_t items_;
    Value state_;
    Vec2 start_;
    bool dragged_ = false;
    double knob_t_ = 0;
};

} // namespace hy::editor
