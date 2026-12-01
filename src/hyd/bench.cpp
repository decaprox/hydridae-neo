// `hy-bench`: the C++ side of the benchmarks of 08-testing-conformance §7 that exist so far, with
// the method of rust:tests/perf/oracle (baseline: tests/perf/baseline.json). Build the `release`
// preset and pin the process (`taskset -c N`) as the baseline README says.
//
//   hy-bench cascade-chain               chain of 1000 `+ 1`, virtual clock: deliveries per second
//   hy-bench metro-jitter [--secs S] [--runs N] [--load N]   `metro 1`, real clock: lateness
//   histogram
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "hy/engine/engine.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using clock_type = std::chrono::steady_clock;

namespace {

double median(std::vector<double> v)
{
    std::ranges::sort(v);
    return v.empty() ? 0.0 : v[v.size() / 2];
}

/// A chain of `n` nodes `+ 1`; returns the head and the tail ids.
std::pair<NodeId, NodeId> build_chain(Engine &e, std::size_t n)
{
    NodeId head, prev;
    for (std::size_t i = 0; i < n; ++i) {
        const NodeId id = *e.add_node_text("+ 1");
        if (i == 0)
            head = id;
        else if (!e.connect(PortRef{prev, 0}, PortRef{id, 0}))
            std::abort();
        prev = id;
    }
    return {head, prev};
}

int cascade_chain()
{
    constexpr std::size_t len = 1000;
    {
        // Correctness first, on its own engine: a probe would slow the timed one down.
        Engine e(nodes_std::make_registry(), ClockMode::Virtual);
        const auto [head, tail] = build_chain(e, len);
        const auto probe = testing::probe(e, tail, 0);
        e.send(PortRef{head, 0}, Value::from(0.0));
        if (probe.values() != std::vector<Value>{Value::from(static_cast<double>(len))}) {
            std::fputs("the chain computes a wrong result\n", stderr);
            return 1;
        }
    }
    Engine e(nodes_std::make_registry(), ClockMode::Virtual);
    const auto [head, tail] = build_chain(e, len);
    (void)tail;
    const PortRef to{head, 0};
    double x = 0;
    const auto run_for = [&](std::chrono::milliseconds d) {
        const auto t0 = clock_type::now();
        while (clock_type::now() - t0 < d)
            for (int i = 0; i < 20; ++i)
                e.send(to, Value::from(x += 1.0));
        return std::chrono::duration<double>(clock_type::now() - t0).count();
    };
    run_for(std::chrono::milliseconds(500)); // warm-up
    std::vector<double> rates, ns;
    for (int s = 0; s < 7; ++s) {
        const auto d0 = e.metrics().deliveries;
        const double secs = run_for(std::chrono::seconds(1));
        const auto deliveries = static_cast<double>(e.metrics().deliveries - d0);
        rates.push_back(deliveries / secs);
        ns.push_back(secs * 1e9 / deliveries);
    }
    if (e.metrics().aborted_cascades != 0)
        return 1;
    std::printf("bench_cascade_chain: chain of %zu `+ 1`, virtual clock, one thread\n", len);
    std::printf("  deliveries_per_s  median %.0f  (min %.0f, max %.0f)\n", median(rates),
                *std::ranges::min_element(rates), *std::ranges::max_element(rates));
    std::printf("  ns_per_delivery   median %.1f\n", median(ns));
    return 0;
}

int metro_jitter(double secs, int runs, int load)
{
    std::vector<double> maxes, means, over;
    for (int r = 0; r < runs; ++r) {
        Engine e(nodes_std::make_registry(), ClockMode::Real);
        (void)e.add_node_text("metro 1 @autostart");
        std::atomic<bool> stop{false}, stop_load{false};
        std::vector<std::thread> busy;
        for (int i = 0; i < load; ++i)
            busy.emplace_back([&] {
                volatile double sink = 0;
                while (!stop_load.load(std::memory_order_relaxed))
                    sink = sink + std::sqrt(static_cast<double>(
                                      clock_type::now().time_since_epoch().count()));
            });
        std::thread timer([&] {
            std::this_thread::sleep_for(std::chrono::duration<double>(secs));
            stop = true;
            e.handle().call([](Engine &) {});
        });
        e.run_realtime(stop, [](std::vector<EngineEvent>) {});
        timer.join();
        stop_load = true;
        for (std::thread &t : busy)
            t.join();
        const Jitter &j = e.metrics().lateness;
        maxes.push_back(static_cast<double>(j.max.count()) / 1e3);
        means.push_back(static_cast<double>(j.mean().count()) / 1e3);
        std::uint64_t late = 0;
        for (std::size_t b = 3; b < j.buckets.size(); ++b) // > 500 us .. : buckets 3.. are > 500 us
            late += j.buckets[b];
        std::printf("  run %d: %llu ticks, mean %.3f us, max %.1f us, >500us: %llu\n", r + 1,
                    static_cast<unsigned long long>(j.count), means.back(), maxes.back(),
                    static_cast<unsigned long long>(late));
        (void)over;
    }
    std::printf("bench_metro_jitter (%s): mean_us median %.3f, max_us median %.1f\n",
                load ? "load" : "idle", median(means), median(maxes));
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fputs(
            "usage: hy-bench cascade-chain | metro-jitter [--secs S] [--runs N] [--load N]\n",
            stderr);
        return 2;
    }
    const std::string cmd = argv[1];
    if (cmd == "cascade-chain")
        return cascade_chain();
    if (cmd == "metro-jitter") {
        double secs = 30;
        int runs = 3, load = 0;
        for (int i = 2; i + 1 < argc; i += 2) {
            if (!std::strcmp(argv[i], "--secs"))
                secs = std::atof(argv[i + 1]);
            else if (!std::strcmp(argv[i], "--runs"))
                runs = std::atoi(argv[i + 1]);
            else if (!std::strcmp(argv[i], "--load"))
                load = std::atoi(argv[i + 1]);
        }
        return metro_jitter(secs, runs, load);
    }
    std::fprintf(stderr, "unknown benchmark `%s`\n", cmd.c_str());
    return 2;
}
