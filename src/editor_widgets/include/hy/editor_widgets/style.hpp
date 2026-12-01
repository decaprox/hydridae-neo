// The style of the whole application (06-editor §13.1): a Qt style sheet built from the Look, so
// that the chrome around the canvas (menus, docks, fields, thin scroll bars without arrows) is of
// one piece with it.
#pragma once

#include <QString>

#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

/// The style sheet for `look`; `scale` is the UI scale (1 = 100 %).
QString app_stylesheet(const editor::Look &look, double scale = 1.0);

} // namespace hy::editor_widgets
