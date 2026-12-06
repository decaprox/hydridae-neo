#include "realtime.hpp"

#include <charconv>

namespace hy::hyd {

namespace {

std::optional<int> to_int(const std::string &s)
{
    int v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc() || end != s.data() + s.size())
        return std::nullopt;
    return v;
}

} // namespace

std::expected<sys::RtOptions, std::string> rt_options(const RtFlags &flags,
                                                      const std::optional<std::string> &env)
{
    sys::RtOptions o;
    if (flags.mode) {
        const auto m = sys::parse_rt_mode(*flags.mode);
        if (!m)
            return std::unexpected("--rt: expected off, auto or on, got '" + *flags.mode + "'");
        o.mode = *m;
    } else if (env && !env->empty()) {
        const auto m = sys::parse_rt_mode(*env);
        if (!m)
            return std::unexpected("HYD_RT: expected off, auto or on, got '" + *env + "'");
        o.mode = *m;
    } else if (flags.priority) {
        o.mode = sys::RtMode::On; // `--rt-prio N` alone (01 §2)
    }
    if (flags.priority) {
        const auto p = to_int(*flags.priority);
        if (!p || *p < 1 || *p > sys::kMaxRtPriority)
            return std::unexpected("--rt-prio: expected 1.." + std::to_string(sys::kMaxRtPriority) +
                                   ", got '" + *flags.priority + "'");
        o.priority = *p;
    }
    if (flags.cpu) {
        const auto c = to_int(*flags.cpu);
        if (!c || *c < 0)
            return std::unexpected("--rt-cpu: expected a CPU number, got '" + *flags.cpu + "'");
        o.cpu = c;
    }
    o.mlock = flags.mlock;
    return o;
}

std::string rt_summary(const RtOutcome &o)
{
    const sys::RtPlan &p = o.plan;
    std::string kernel = o.kernel.preempt_rt ? "PREEMPT_RT kernel" : "kernel";
    if (!o.kernel.version.empty())
        kernel += " " + o.kernel.version;
    if (!o.kernel.preempt_rt)
        kernel += ", not PREEMPT_RT";
    std::string out = "realtime: ";
    if (!p.fifo) {
        out += "off (" + p.why;
        if (p.why == "not a PREEMPT_RT kernel")
            out += "; --rt on to force it";
        out += ")";
    } else if (o.fifo_problem) {
        out += "not set, the scheduler runs at normal priority: " + *o.fifo_problem;
    } else {
        out += "scheduler thread SCHED_FIFO " + std::to_string(p.priority);
        if (p.cpu)
            out += " on CPU " + std::to_string(*p.cpu);
    }
    if (p.mlock)
        out += o.mlock_problem ? "; memory not locked: " + *o.mlock_problem : ", memory locked";
    if (p.fifo)
        out += " (" + (p.why == "--rt on" ? p.why + "; " : std::string()) + kernel + ")";
    return out;
}

} // namespace hy::hyd
