// Serial nodes (07 §4): `serial <path> [baud]`, `serial.ports`. QSerialPort on the IO thread.
#pragma once

#include "hy/engine/node.hpp"

namespace hy::io_serial {

void register_nodes(Registry &registry);

} // namespace hy::io_serial
