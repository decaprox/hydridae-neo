// The vector icons of the widget kinds (06-editor §7): drawn with QPainter, no files; colours come
// from the Look. The kinds and their order are `editor::widget_order()`.
#pragma once

#include <string_view>

#include <QIcon>
#include <QPainter>
#include <QRectF>

#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

/// Whether `kind` has its own icon (it is in `widget_order()`); others get a "?".
bool has_icon(std::string_view kind) noexcept;

/// Draws the icon of `kind` into the square `rect`.
void draw_icon(QPainter &p, std::string_view kind, const QRectF &rect, const editor::Look &look);

/// The icon as a pixmap-based QIcon of `size` logical pixels (crisp on high-DPI screens).
/// The theme with every colour of data (ports, series, marks, the error) turned into the ink of
/// its text: the icons of the palette are monochrome (owner, 2026-12-03).
editor::Look monochrome(editor::Look look);

QIcon widget_icon(std::string_view kind, int size, const editor::Look &look);

} // namespace hy::editor_widgets
