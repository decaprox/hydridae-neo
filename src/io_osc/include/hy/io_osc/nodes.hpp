// OSC nodes (07 §4): `osc.recv <port> [@bind]`, `osc.send <host> <port>`.
#pragma once

#include "hy/engine/node.hpp"

namespace hy::io_osc {

void register_nodes(Registry &registry);

} // namespace hy::io_osc
