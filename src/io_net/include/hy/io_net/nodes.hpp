// Network nodes (07 §4): `http.request`, `http.server`, `ws.client` on Qt Network.
#pragma once

#include "hy/engine/node.hpp"

namespace hy::io_net {

void register_nodes(Registry &registry);

} // namespace hy::io_net
