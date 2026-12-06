#include "hy/sys/rt.hpp"

#include <array>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef __linux__
#include <malloc.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace hy::sys {

std::optional<RtMode> parse_rt_mode(std::string_view text)
{
    if (text == "off" || text == "0" || text == "no" || text == "false")
        return RtMode::Off;
    if (text == "auto")
        return RtMode::Auto;
    if (text == "on" || text == "1" || text == "yes" || text == "true")
        return RtMode::On;
    return std::nullopt;
}

std::string_view to_string(RtMode mode)
{
    switch (mode) {
    case RtMode::Off:
        return "off";
    case RtMode::Auto:
        return "auto";
    case RtMode::On:
        return "on";
    }
    return "auto";
}

bool is_preempt_rt(std::optional<std::string_view> sys_realtime, std::string_view uname_version)
{
    if (sys_realtime) {
        std::string_view v = *sys_realtime;
        while (!v.empty() && (v.back() == '\n' || v.back() == ' '))
            v.remove_suffix(1);
        return v == "1";
    }
    // older kernels without the file: "#1 SMP PREEMPT_RT Debian 6.1.0-rt..."
    return uname_version.find("PREEMPT_RT") != std::string_view::npos;
}

KernelRt kernel_rt()
{
    KernelRt k;
    std::optional<std::string> file;
    if (std::ifstream in("/sys/kernel/realtime"); in) {
        std::ostringstream ss;
        ss << in.rdbuf();
        file = ss.str();
    }
    std::string version;
#ifdef __linux__
    if (utsname u{}; ::uname(&u) == 0) {
        version = u.version;
        k.version = u.release;
    }
#endif
    k.preempt_rt = is_preempt_rt(file, version);
    return k;
}

RtPlan plan_rt(const RtOptions &options, const KernelRt &kernel)
{
    RtPlan p;
    p.priority = options.priority;
    p.cpu = options.cpu;
    switch (options.mode) {
    case RtMode::Off:
        p.why = "--rt off";
        break;
    case RtMode::On:
        p.fifo = true;
        p.why = "--rt on";
        break;
    case RtMode::Auto:
        p.fifo = kernel.preempt_rt;
        p.why = kernel.preempt_rt ? "PREEMPT_RT kernel" : "not a PREEMPT_RT kernel";
        break;
    }
    p.mlock = options.mlock.value_or(p.fifo);
    return p;
}

std::optional<std::string> lock_memory()
{
#ifdef __linux__
    // with MCL_FUTURE every later mapping counts against RLIMIT_MEMLOCK: under a small limit the
    // allocations of the running engine (thread stacks, malloc) would start to fail - not at all
    if (rlimit rl{};
        ::geteuid() != 0 && ::getrlimit(RLIMIT_MEMLOCK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY)
        return "RLIMIT_MEMLOCK is " + std::to_string(rl.rlim_cur / 1024) +
               " KB, not unlimited (`ulimit -l unlimited`, LimitMEMLOCK=infinity in a systemd "
               "unit, `@audio - memlock unlimited` in /etc/security/limits.conf)";
    int flags = MCL_CURRENT | MCL_FUTURE;
#ifdef MCL_ONFAULT
    flags |= MCL_ONFAULT;
#endif
    if (::mlockall(flags) != 0) {
        const int err = errno;
        std::string text = std::string("mlockall: ") + std::strerror(err);
        if (err == ENOMEM || err == EPERM)
            text += " (RLIMIT_MEMLOCK: `ulimit -l unlimited`, LimitMEMLOCK=infinity in a systemd "
                    "unit, or CAP_IPC_LOCK)";
        return text;
    }
#ifdef __GLIBC__
    // freed memory stays with the process (it is locked and in the page tables) up to 64 MB;
    // blocks from 8 MB (video frames, long arrays) still come from mmap and go back at once
    ::mallopt(M_TRIM_THRESHOLD, 64 << 20);
    ::mallopt(M_MMAP_THRESHOLD, 8 << 20);
#endif
    return std::nullopt;
#else
    return std::string("memory locking is supported on Linux only");
#endif
}

namespace {

#ifdef __linux__
/// Touches `bytes` of the stack below the caller, so that its pages are there (and locked).
[[gnu::noinline]] void prefault_stack()
{
    constexpr std::size_t kBytes =
        std::size_t{256} * 1024;           // threads have 8 MB; cascades go this deep
    std::array<unsigned char, kBytes> buf; // NOLINT(cppcoreguidelines-pro-type-member-init)
    std::memset(buf.data(), 0, kBytes);
    asm volatile("" : : "r"(buf.data()) : "memory"); // the writes stay
}
#endif

} // namespace

std::optional<std::string> make_thread_realtime(int priority, std::optional<int> cpu)
{
#ifdef __linux__
    std::string problems;
    const auto add = [&problems](const std::string &p) {
        problems += problems.empty() ? p : "; " + p;
    };
    if (priority < 1 || priority > kMaxRtPriority)
        return "priority " + std::to_string(priority) + " is not in 1.." +
               std::to_string(kMaxRtPriority);
    sched_param sp{};
    sp.sched_priority = priority;
    // 0: the calling thread (Linux schedules threads)
    if (::sched_setscheduler(0, SCHED_FIFO | SCHED_RESET_ON_FORK, &sp) != 0) {
        const int err = errno;
        std::string text = "SCHED_FIFO " + std::to_string(priority) + ": " + std::strerror(err);
        if (err == EPERM) {
            rlimit rl{};
            ::getrlimit(RLIMIT_RTPRIO, &rl);
            text += " (RLIMIT_RTPRIO " +
                    (rl.rlim_cur == RLIM_INFINITY ? std::string("unlimited")
                                                  : std::to_string(rl.rlim_cur)) +
                    ": LimitRTPRIO=" + std::to_string(kMaxRtPriority) +
                    " in a systemd unit, `@audio - rtprio 95` in "
                    "/etc/security/limits.conf, or CAP_SYS_NICE)";
        }
        add(text);
    }
    if (cpu) {
        cpu_set_t set;
        CPU_ZERO(&set);
        if (*cpu < 0 || *cpu >= CPU_SETSIZE) {
            add("cpu " + std::to_string(*cpu) + ": no such CPU");
        } else {
            CPU_SET(static_cast<unsigned>(*cpu), &set);
            if (::sched_setaffinity(0, sizeof set, &set) != 0)
                add("cpu " + std::to_string(*cpu) + ": " + std::strerror(errno));
        }
    }
    prefault_stack();
    if (problems.empty())
        return std::nullopt;
    return problems;
#else
    (void)priority;
    (void)cpu;
    return std::string("real-time scheduling is supported on Linux only");
#endif
}

std::string thread_policy()
{
#ifdef __linux__
    const int policy = ::sched_getscheduler(0);
    sched_param sp{};
    ::sched_getparam(0, &sp);
    switch (policy & ~SCHED_RESET_ON_FORK) {
    case SCHED_FIFO:
        return "SCHED_FIFO " + std::to_string(sp.sched_priority);
    case SCHED_RR:
        return "SCHED_RR " + std::to_string(sp.sched_priority);
    case SCHED_OTHER:
        return "SCHED_OTHER";
    default:
        return "policy " + std::to_string(policy);
    }
#else
    return "SCHED_OTHER";
#endif
}

} // namespace hy::sys
