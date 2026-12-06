// `hyd run` and `hyd serve` on a PREEMPT_RT kernel (X-04, X-47): the options, and what the engine
// says about them. The work itself is hy::sys (rt.hpp).
#pragma once

#include <expected>
#include <optional>
#include <string>

#include "hy/sys/rt.hpp"

namespace hy::hyd {

/// The flags as given.
struct RtFlags
{
    std::optional<std::string> mode;     // --rt
    std::optional<std::string> priority; // --rt-prio
    std::optional<std::string> cpu;      // --rt-cpu
    std::optional<bool> mlock;           // --mlock / --no-mlock
};

/// The mode: --rt, else `env` (HYD_RT), else `on` when --rt-prio is given, else `auto`.
std::expected<sys::RtOptions, std::string> rt_options(const RtFlags &flags,
                                                      const std::optional<std::string> &env);

/// What happened, for the log.
struct RtOutcome
{
    sys::KernelRt kernel;
    sys::RtPlan plan;
    std::optional<std::string> mlock_problem; // when plan.mlock
    std::optional<std::string> fifo_problem;  // when plan.fifo
};

/// One line: "realtime: SCHED_FIFO 49, memory locked (PREEMPT_RT kernel 6.12-rt ...)",
/// "realtime: off (not a PREEMPT_RT kernel; --rt on to force it)", ...
std::string rt_summary(const RtOutcome &o);

} // namespace hy::hyd
