// MQTT nodes (07 §4): `mqtt.sub`, `mqtt.pub` on libmosquitto (its own network thread).
#pragma once

#include "hy/engine/node.hpp"

namespace hy::io_mqtt {

void register_nodes(Registry &registry);

} // namespace hy::io_mqtt
