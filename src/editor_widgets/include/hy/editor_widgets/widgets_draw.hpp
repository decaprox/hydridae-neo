// Drawing of the widget kinds (06-editor §7): shared by the patch canvas and the panel. The
// content is normative (what is shown follows the state from the engine, 05-nodes §5), pixels are
// not.
#pragma once

#include <cstdint>
#include <unordered_map>

#include <QElapsedTimer>
#include <QFont>
#include <QPainter>
#include <QRectF>
#include <QString>
#include <QTextDocument>

#include "hy/editor_core/look.hpp"
#include "hy/editor_core/video_view.hpp"
#include "hy/protocol/messages.hpp"

namespace hy::editor_widgets {

/// Draws the widget `n` into `rect`. `state` is the engine's value for it (nullptr: none yet);
/// `zoom` scales the text (lines keep the widths of the drawing, editor-style §4.12.1); `flash`
/// (0..1) lights a button that has just fired (see `FlashTracker`). A selected widget looks the
/// same: its dimensions are drawn by the view. `video` (a `video` widget only): the local zoom and
/// pan, the pointer of the pixel inspector and the ROI being drawn (nullptr: the whole frame,
/// nothing else). `locked`: the patch is in run mode (a `note` then has no frame and no fill, only
/// its text; in edit mode a dashed frame shows where it is). `wired`: drawn in a patch, not on the
/// panel: `@label` then starts to the right of the wire that comes to the first inlet.
void draw_widget(QPainter &p, const protocol::NodeView &n, const QRectF &rect, const Value *state,
                 const editor::Look &look, double zoom, double flash = 0,
                 const editor::VideoOverlay *video = nullptr, bool locked = false,
                 bool wired = false);

/// The JPEG of a `video` state decoded (cached by the frame hash and its `view`; a null image
/// without one). Public for the tests.
QImage video_image(const Value &state);

/// A note as it lies on the panel (M12-05): only the text, in the colour of its `@tone`, inset by
/// `note_pad_x`/`note_pad_y` panel units; no frame (a selected note gets dimensions from the view).
void draw_note_text(QPainter &p, const protocol::NodeView &n, const QRectF &rect,
                    const editor::Look &look, double zoom);
/// How high the text of a note is when laid out for `width` panel units, with the insets: what the
/// panel sets as its height once the user is done writing. An empty note: `note_line_height_units`.
double note_text_height(const QString &markdown, double width);
/// The insets of the text of a note on the panel, and the height of one line, in panel units.
inline constexpr double note_pad_x = 4, note_pad_y = 4;
inline constexpr double note_line_height_units()
{
    return 31;
}
/// The size of the text of a note (S), patch or panel units; the headings are M, L and XL.
inline constexpr double note_px = 12;
/// The pixel size of a block of heading `level` (0: a paragraph) over a text of `base` pixels:
/// 12 / 16 / 24 / 36 at the size of a note.
double note_heading_px(int level, double base);
/// The font of a note: monospace, as the text of the nodes (editor-style §4.9).
QFont note_font(double px);
/// Gives the headings of a note the sizes of the four steps, whatever Markdown made of them.
void style_note_headings(QTextDocument &doc, double base);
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
