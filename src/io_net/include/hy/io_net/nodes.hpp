// Network nodes (07 §4): `http.request`, `http.server`, `ws.client` on Qt Network; `mdns.browse`,
// `mdns.advertise` (a minimal mDNS on QUdpSocket).
#pragma once

#include "hy/engine/node.hpp"

namespace hy::io_net {

/// http.*, ws.client and the mDNS nodes.
void register_nodes(Registry &registry);
/// Only mdns.browse and mdns.advertise.
void register_mdns_nodes(Registry &registry);

} // namespace hy::io_net
