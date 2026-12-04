// The `esp32` node: an ESP32 on a serial port, with a firmware built from the patch (its pins and
// sensors are the node's ports). Qt: QSerialPort and the PlatformIO process on the IO thread.
#pragma once

#include "hy/engine/node.hpp"

namespace hy::io_esp32 {

void register_nodes(Registry &registry);

} // namespace hy::io_esp32
