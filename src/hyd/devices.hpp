// The device nodes `hyd` was built with (07 §3–4): each enabled device module registers its
// types; a module that is not built leaves them unknown (`hyd check` says ``unknown node type``).
#pragma once

#include <string>
#include <vector>

#include "hy/engine/node.hpp"

namespace hy::hyd {

void register_devices(Registry &registry);

/// Names of the device modules in this build, e.g. {"serial", "osc"} (for `hyd --version`).
std::vector<std::string> device_modules();

} // namespace hy::hyd
