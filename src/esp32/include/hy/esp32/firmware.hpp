// The firmware of a config as a PlatformIO project, and where PlatformIO is. Qt-free.
#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "hy/esp32/config.hpp"

namespace hy::esp32 {

struct Project
{
    std::string platformio_ini;
    std::string main_cpp;
};

/// The project of a config without problems() (the generated code assumes a valid config).
Project generate(const Config &c);
/// firmware/esp32/hyserial/hylink.h, embedded at build time.
std::string_view hylink_source() noexcept;

/// $XDG_CACHE_HOME/hydridae/esp32/<board>-<hash> (~/.cache when unset): one project per config,
/// so going back to an earlier one builds nothing.
std::filesystem::path project_dir(const Config &c);
/// Writes the project (files that did not change are left alone, PlatformIO's build stays).
std::expected<std::filesystem::path, std::string> write_project(const Config &c,
                                                                const std::filesystem::path &dir);

/// The venv PlatformIO is installed in (the engine's Python venv); "" for none.
void set_venv(std::string venv);
/// `pio`: $HYD_PIO, <venv>/bin/pio, `pio` or `platformio` on PATH, ~/.platformio/penv/bin/pio.
std::optional<std::filesystem::path> find_pio();

} // namespace hy::esp32
