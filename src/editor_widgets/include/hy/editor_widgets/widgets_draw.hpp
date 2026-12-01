// Drawing of the widget kinds (06-editor §7): shared by the patch canvas and the panel. The
// content is normative (what is shown follows the state from the engine, 05-nodes §5), pixels are
// not.
#pragma once

#include <QPainter>
#include <QRectF>

#include "hy/editor_core/look.hpp"
#include "hy/protocol/messages.hpp"

namespace hy::editor_widgets {

/// Draws the widget `n` into `rect`. `state` is the engine's value for it (nullptr: none yet);
/// `zoom` scales text and strokes; `selected` and `failing` set the frame.
void draw_widget(QPainter &p, const protocol::NodeView &n, const QRectF &rect, const Value *state,
                 const editor::Look &look, double zoom, bool selected = false);

/// Series colours of the charts (06 §5).
extern const QColor series_colors[6];

} // namespace hy::editor_widgets
