// Drawing of the widget kinds (06-editor §7): shared by the patch canvas and the panel. The
// content is normative (what is shown follows the state from the engine, 05-nodes §5), pixels are
// not.
#pragma once

#include <cstdint>
#include <unordered_map>

#include <QElapsedTimer>
#include <QPainter>
#include <QRectF>
#include <QString>

#include "hy/editor_core/look.hpp"
#include "hy/protocol/messages.hpp"

namespace hy::editor_widgets {

/// Draws the widget `n` into `rect`. `state` is the engine's value for it (nullptr: none yet);
/// `zoom` scales text and strokes; `selected` sets the frame; `flash` (0..1) lights a button that
/// has just fired (see `FlashTracker`).
void draw_widget(QPainter &p, const protocol::NodeView &n, const QRectF &rect, const Value *state,
                 const editor::Look &look, double zoom, bool selected = false, double flash = 0);

/// A note as it lies on the panel (M12-05): only the text, in the colour of its `@tone`, inset by
/// `note_pad_x`/`note_pad_y` panel units; no frame (Arrange draws its own dashed one).
void draw_note_text(QPainter &p, const protocol::NodeView &n, const QRectF &rect,
                    const editor::Look &look, double zoom);
/// How high the text of a note is when laid out for `width` panel units, with the insets: what the
/// panel sets as its height once the user is done writing. At least one line.
double note_text_height(const QString &markdown, double width);
/// The insets of the text of a note on the panel, and the height of one line, in panel units.
inline constexpr double note_pad_x = 6, note_pad_y = 4;
inline constexpr double note_line_height_units()
{
    return 31;
}
/// The colour of a tone (`text`, `weak`, `dim`) on a theme.
QColor note_tone_color(const std::string &tone, const editor::Look &look);

/// Remembers the last state of buttons and tells how bright each one flashes now: a press (the
/// state, a counter, changes) lights it and the light fades in 250 ms.
class FlashTracker
{
public:
    /// The flash level of node `id` (0..1) for its current `state`; call it while drawing.
    double level(std::uint64_t id, const Value *state);
    /// Whether anything still flashes after the last calls: repaint again soon.
    bool active() const noexcept { return active_; }
    void reset_round() noexcept { active_ = false; }

private:
    struct Entry
    {
        std::int64_t last = 0;
        bool seen = false;
        QElapsedTimer since;
        bool lit = false;
    };
    std::unordered_map<std::uint64_t, Entry> entries_;
    bool active_ = false;
};

/// The Markdown of a note as it is drawn and edited: a line break in the text is a line break on
/// the screen (plain Markdown would join the lines), except inside a fenced code block.
QString note_display_markdown(const QString &markdown);

} // namespace hy::editor_widgets
