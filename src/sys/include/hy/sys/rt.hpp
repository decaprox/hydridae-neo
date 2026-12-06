// Real-time scheduling of the engine (X-04, X-47): the scheduler thread at SCHED_FIFO, memory
// locked, on a PREEMPT_RT kernel by itself (`--rt auto`), on any kernel when asked (`--rt on`),
// never with
// `--rt off`. Errors are warnings, not refusals (01 §2): the engine runs at normal priority then.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace hy::sys {

enum class RtMode : std::uint8_t {
    Off,  // normal priority, nothing locked
    Auto, // real-time when the kernel is PREEMPT_RT (the default)
    On,   // real-time on any kernel
};

/// "off", "auto", "on" (also "0"/"1", "no"/"yes", "false"/"true"); nullopt for anything else.
std::optional<RtMode> parse_rt_mode(std::string_view text);
std::string_view to_string(RtMode mode);

/// SCHED_FIFO of the scheduler thread: below the threaded interrupts of a PREEMPT_RT kernel (50),
/// which the devices' IO needs, above every normal thread.
inline constexpr int kDefaultRtPriority = 49;
inline constexpr int kMaxRtPriority = 98; // 99: the kernel's own watchdogs and migration

struct KernelRt
{
    bool preempt_rt = false;
    std::string version; // `uname -r`, for the log
};

/// `/sys/kernel/realtime` (its content, nullopt when there is no such file) and `uname -v`: "1"
/// in the file, or PREEMPT_RT in the version, is a PREEMPT_RT kernel.
bool is_preempt_rt(std::optional<std::string_view> sys_realtime, std::string_view uname_version);
/// Of the running kernel.
KernelRt kernel_rt();

struct RtOptions
{
    RtMode mode = RtMode::Auto;
    int priority = kDefaultRtPriority; // 1..98
    std::optional<bool> mlock;         // nullopt: when real-time
    std::optional<int> cpu;            // pin the scheduler thread to this CPU
};

/// What to do on this kernel.
struct RtPlan
{
    bool fifo = false;  // the scheduler thread at SCHED_FIFO `priority`
    bool mlock = false; // the process's memory locked
    int priority = kDefaultRtPriority;
    std::optional<int> cpu;
    std::string why; // for the log: "PREEMPT_RT kernel", "--rt on", "--rt off", ...
};
RtPlan plan_rt(const RtOptions &options, const KernelRt &kernel);

/// Process-wide, once, best before the threads start: mlockall(MCL_CURRENT | MCL_FUTURE |
/// MCL_ONFAULT) (pages are locked as they are touched: the stacks of threads are not filled in
/// advance) and glibc's malloc that keeps freed memory instead of giving it back to the kernel
/// (no page faults when it is taken again). nullopt, or what went wrong.
std::optional<std::string> lock_memory();

/// The calling thread: SCHED_FIFO `priority` with SCHED_RESET_ON_FORK (threads it starts — Python
/// workers, device threads — get the normal policy, not its priority), pinned to `cpu`, and its
/// stack touched so that the first deep cascade does not fault. nullopt, or what went wrong.
std::optional<std::string> make_thread_realtime(int priority, std::optional<int> cpu);

/// The calling thread's policy, e.g. "SCHED_FIFO 49" or "SCHED_OTHER".
std::string thread_policy();

} // namespace hy::sys
