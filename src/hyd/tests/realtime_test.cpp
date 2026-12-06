// Real time on a PREEMPT_RT kernel (X-47): the flags of `hyd run`/`serve` and the log line.
#include "catch_amalgamated.hpp"
#include "realtime.hpp"

using namespace hy::hyd;
using hy::sys::RtMode;

TEST_CASE("--rt, HYD_RT and --rt-prio give the mode", "[hyd][rt]")
{
    RtFlags f;
    REQUIRE(rt_options(f, std::nullopt)->mode == RtMode::Auto); // the default
    REQUIRE(rt_options(f, "")->mode == RtMode::Auto);
    REQUIRE(rt_options(f, "off")->mode == RtMode::Off);
    f.priority = "70";
    REQUIRE(rt_options(f, std::nullopt)->mode == RtMode::On); // --rt-prio alone: on
    REQUIRE(rt_options(f, std::nullopt)->priority == 70);
    REQUIRE(rt_options(f, "off")->mode == RtMode::Off); // HYD_RT=off still turns it off
    f.mode = "auto";
    REQUIRE(rt_options(f, "on")->mode == RtMode::Auto); // the flag wins
    f.mode = "off";
    REQUIRE(rt_options(f, "on")->mode == RtMode::Off);
    f.cpu = "2";
    f.mlock = false;
    const auto o = rt_options(f, std::nullopt);
    REQUIRE(o->cpu == 2);
    REQUIRE(o->mlock == false);
}

TEST_CASE("bad values of the real-time flags are errors", "[hyd][rt]")
{
    RtFlags f;
    f.mode = "always";
    REQUIRE(rt_options(f, std::nullopt).error() == "--rt: expected off, auto or on, got 'always'");
    f = {};
    REQUIRE(rt_options(f, "fifo").error() == "HYD_RT: expected off, auto or on, got 'fifo'");
    for (const char *bad : {"0", "99", "x", "5x", ""}) {
        f = {};
        f.priority = bad;
        REQUIRE(rt_options(f, std::nullopt).error() ==
                std::string("--rt-prio: expected 1..98, got '") + bad + "'");
    }
    f = {};
    f.cpu = "-1";
    REQUIRE(rt_options(f, std::nullopt).error() == "--rt-cpu: expected a CPU number, got '-1'");
}

TEST_CASE("the real-time line of the log", "[hyd][rt]")
{
    RtOutcome o;
    o.kernel = {.preempt_rt = true, .version = "6.12.0-rt-arm64"};
    o.plan = hy::sys::plan_rt({}, o.kernel);
    REQUIRE(rt_summary(o) == "realtime: scheduler thread SCHED_FIFO 49, memory locked "
                             "(PREEMPT_RT kernel 6.12.0-rt-arm64)");
    o.mlock_problem = "RLIMIT_MEMLOCK is 8192 KB";
    o.fifo_problem = "SCHED_FIFO 49: Operation not permitted";
    REQUIRE(rt_summary(o) ==
            "realtime: not set, the scheduler runs at normal priority: SCHED_FIFO 49: Operation "
            "not permitted; memory not locked: RLIMIT_MEMLOCK is 8192 KB (PREEMPT_RT kernel "
            "6.12.0-rt-arm64)");

    o = {};
    o.kernel = {.preempt_rt = false, .version = "7.3.4+deb14-amd64"};
    o.plan = hy::sys::plan_rt({}, o.kernel);
    REQUIRE(rt_summary(o) == "realtime: off (not a PREEMPT_RT kernel; --rt on to force it)");
    hy::sys::RtOptions on;
    on.mode = RtMode::On;
    on.priority = 60;
    on.cpu = 3;
    on.mlock = false;
    o.plan = hy::sys::plan_rt(on, o.kernel);
    REQUIRE(rt_summary(o) == "realtime: scheduler thread SCHED_FIFO 60 on CPU 3 (--rt on; kernel "
                             "7.3.4+deb14-amd64, not PREEMPT_RT)");
    hy::sys::RtOptions off;
    off.mode = RtMode::Off;
    o.plan = hy::sys::plan_rt(off, {.preempt_rt = true, .version = "6.12-rt"});
    REQUIRE(rt_summary(o) == "realtime: off (--rt off)");
}
