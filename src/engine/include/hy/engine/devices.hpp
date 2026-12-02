// What every device node shares (07 §3, ADR-0006): the reconnect interval, the status line and
// its outlet, secrets from the environment. Qt-free: nodes on their own threads use it too.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

#include "hy/engine/ctx.hpp"

namespace hy::devices {

/// How long a device node waits before it reconnects (07 §3 p. 3).
inline constexpr std::chrono::milliseconds reconnect_interval{2000};

/// The device categories the Devices window reads (07 §3 p. 6).
inline constexpr std::string_view category_device = "device";

/// A connection state: shown under the node (`ctx.set_status`) and, when the node has one, sent
/// from its status outlet as a symbol (`connected`, `disconnected`, `error`…).
inline void report_status(Ctx &ctx, std::string_view state,
                          std::optional<std::size_t> outlet = std::nullopt)
{
    ctx.set_status(std::string(state));
    if (outlet)
        ctx.emit(*outlet, Value::symbol(state));
}

/// A secret (a password) from the environment only, never from the patch (07 §3 p. 5). Empty
/// variables count as unset.
inline std::optional<std::string> secret_from_env(const char *variable)
{
    const char *v = std::getenv(variable);
    if (!v || !*v)
        return std::nullopt;
    return std::string(v);
}

} // namespace hy::devices
