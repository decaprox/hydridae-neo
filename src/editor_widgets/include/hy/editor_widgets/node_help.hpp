// The help of a node (F1, 06-editor §12): an example patch built into the editor.
#pragma once

#include <optional>

#include "hy/core/patch.hpp"
#include "hy/core/ports.hpp"

namespace hy::editor_widgets {

/// The example of `doc`: the one written by hand (examples/nodes/) if there is one, otherwise the
/// generated one (examples/help/) with a note of what the reference says. A type without either
/// (an abstraction, a plugin, a node of a Python library) gets the note and the node alone.
std::optional<Patch> node_help(const NodeDoc &doc);

} // namespace hy::editor_widgets
