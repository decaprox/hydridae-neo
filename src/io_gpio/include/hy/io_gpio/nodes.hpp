// GPIO nodes (07 §4): `gpio.in`, `gpio.out`, `gpio.lines` on libgpiod >= 2.
#pragma once

#include <filesystem>
#include <string_view>

#include "hy/engine/node.hpp"

namespace hy::io_gpio {

void register_nodes(Registry &registry);

/// `gpiochip0` -> `/dev/gpiochip0`; an absolute path stays.
std::filesystem::path chip_path(std::string_view s);

} // namespace hy::io_gpio
