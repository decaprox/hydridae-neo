// Bluetooth LE nodes (07 §4.1): `ow18b`, `ble.scan` on Qt Bluetooth, on the IO thread.
#pragma once

#include "hy/engine/node.hpp"

namespace hy::io_ble {

void register_nodes(Registry &registry);

} // namespace hy::io_ble
