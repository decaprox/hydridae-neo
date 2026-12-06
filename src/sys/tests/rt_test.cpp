#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

#include "catch_amalgamated.hpp"
#include "hy/sys/pi_mutex.hpp"
#include "hy/sys/rt.hpp"

using namespace hy::sys;
using namespace std::chrono_literals;

TEST_CASE("rt: modes from text and back", "[rt]")
{
    REQUIRE(parse_rt_mode("off") == RtMode::Off);
    REQUIRE(parse_rt_mode("0") == RtMode::Off);
    REQUIRE(parse_rt_mode("no") == RtMode::Off);
    REQUIRE(parse_rt_mode("auto") == RtMode::Auto);
    REQUIRE(parse_rt_mode("on") == RtMode::On);
    REQUIRE(parse_rt_mode("yes") == RtMode::On);
    REQUIRE_FALSE(parse_rt_mode(""));
    REQUIRE_FALSE(parse_rt_mode("ON"));
    REQUIRE_FALSE(parse_rt_mode("fifo"));
    for (const RtMode m : {RtMode::Off, RtMode::Auto, RtMode::On})
        REQUIRE(parse_rt_mode(to_string(m)) == m);
}

TEST_CASE("rt: a PREEMPT_RT kernel by /sys/kernel/realtime, else by uname -v", "[rt]")
{
    REQUIRE(is_preempt_rt("1\n", "#1 SMP PREEMPT_DYNAMIC"));
    REQUIRE(is_preempt_rt("1", ""));
    REQUIRE_FALSE(is_preempt_rt("0\n", "#1 SMP PREEMPT_RT")); // the file wins
    REQUIRE(is_preempt_rt(std::nullopt, "#1 SMP PREEMPT_RT Debian 6.1.0-rt-amd64"));
    REQUIRE_FALSE(is_preempt_rt(std::nullopt, "#1 SMP PREEMPT_DYNAMIC Debian 7.3.4-1"));
    REQUIRE_FALSE(is_preempt_rt(std::nullopt, ""));
    const KernelRt k = kernel_rt(); // whatever this machine runs: it does not throw
    REQUIRE_FALSE(k.version.empty());
}

TEST_CASE("rt: the plan by mode and kernel", "[rt]")
{
    const KernelRt rt{.preempt_rt = true, .version = "6.12-rt"};
    const KernelRt plain{.preempt_rt = false, .version = "6.12"};
    RtOptions o;
    SECTION("auto follows the kernel")
    {
        RtPlan p = plan_rt(o, rt);
        REQUIRE(p.fifo);
        REQUIRE(p.mlock);
        REQUIRE(p.priority == kDefaultRtPriority);
        REQUIRE(p.why == "PREEMPT_RT kernel");
        p = plan_rt(o, plain);
        REQUIRE_FALSE(p.fifo);
        REQUIRE_FALSE(p.mlock);
        REQUIRE(p.why == "not a PREEMPT_RT kernel");
    }
    SECTION("on: any kernel")
    {
        o.mode = RtMode::On;
        o.priority = 70;
        o.cpu = 3;
        const RtPlan p = plan_rt(o, plain);
        REQUIRE(p.fifo);
        REQUIRE(p.mlock);
        REQUIRE(p.priority == 70);
        REQUIRE(p.cpu == 3);
    }
    SECTION("off: nothing, even on a PREEMPT_RT kernel")
    {
        o.mode = RtMode::Off;
        const RtPlan p = plan_rt(o, rt);
        REQUIRE_FALSE(p.fifo);
        REQUIRE_FALSE(p.mlock);
        REQUIRE(p.why == "--rt off");
    }
    SECTION("mlock on its own")
    {
        o.mode = RtMode::Off;
        o.mlock = true;
        REQUIRE(plan_rt(o, plain).mlock);
        o.mode = RtMode::On;
        o.mlock = false;
        const RtPlan p = plan_rt(o, rt);
        REQUIRE(p.fifo);
        REQUIRE_FALSE(p.mlock);
    }
}

TEST_CASE("rt: SCHED_FIFO for the thread, not for the threads it starts", "[rt]")
{
    std::optional<std::string> problem;
    std::string mine, child;
    std::thread t([&] {
        problem = make_thread_realtime(10, std::nullopt);
        mine = thread_policy();
        std::thread c([&] { child = thread_policy(); });
        c.join();
    });
    t.join();
    REQUIRE(child == "SCHED_OTHER");
    if (problem) {
        // no RLIMIT_RTPRIO / CAP_SYS_NICE here: a warning that says what to do
        INFO(*problem);
        REQUIRE(problem->starts_with("SCHED_FIFO 10: "));
        REQUIRE(mine == "SCHED_OTHER");
    } else {
        REQUIRE(mine == "SCHED_FIFO 10");
    }
    REQUIRE(thread_policy() == "SCHED_OTHER"); // the test's thread is untouched

    std::thread bad([&] { problem = make_thread_realtime(0, std::nullopt); });
    bad.join();
    REQUIRE(problem == "priority 0 is not in 1..98");
}

TEST_CASE("PiMutex: a lock with priority inheritance", "[rt]")
{
    PiMutex m;
    {
        std::scoped_lock lock(m);
        bool other = true;
        std::thread([&] { other = m.try_lock(); }).join();
        REQUIRE_FALSE(other);
    }
    REQUIRE(m.try_lock());
    m.unlock();

    // contended: every increment counted
    int n = 0;
    std::thread a([&] {
        for (int i = 0; i < 10000; ++i) {
            std::scoped_lock lock(m);
            ++n;
        }
    });
    for (int i = 0; i < 10000; ++i) {
        std::scoped_lock lock(m);
        ++n;
    }
    a.join();
    REQUIRE(n == 20000);
}

TEST_CASE("PiCondition: timeout and wake-up", "[rt]")
{
    PiMutex m;
    PiCondition cv;
    bool ready = false;
    {
        std::unique_lock lock(m);
        const auto t0 = std::chrono::steady_clock::now();
        REQUIRE_FALSE(cv.wait_for(lock, 20ms, [&] { return ready; }));
        REQUIRE(std::chrono::steady_clock::now() - t0 >= 20ms);
        REQUIRE(lock.owns_lock());
        REQUIRE_FALSE(cv.wait_for(lock, -5ms, [&] { return ready; })); // already passed
    }
    std::thread t([&] {
        std::this_thread::sleep_for(10ms);
        {
            std::scoped_lock lock(m);
            ready = true;
        }
        cv.notify_one();
    });
    {
        std::unique_lock lock(m);
        const auto t0 = std::chrono::steady_clock::now();
        REQUIRE(cv.wait_for(lock, 10s, [&] { return ready; }));
        REQUIRE(std::chrono::steady_clock::now() - t0 < 5s);
    }
    t.join();

    // the deadline arithmetic carries into seconds
    const timespec d = PiCondition::deadline_after(1500ms);
    REQUIRE(d.tv_nsec >= 0);
    REQUIRE(d.tv_nsec < 1'000'000'000);
}
