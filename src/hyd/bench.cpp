// `hy-bench`: the C++ side of the benchmarks of 08-testing-conformance §7 that exist so far, with
// the method of rust:tests/perf/oracle (baseline: tests/perf/baseline.json). Build the `release`
// preset and pin the process (`taskset -c N`) as the baseline README says.
//
//   hy-bench cascade-chain               chain of 1000 `+ 1`, virtual clock: deliveries per second
//   hy-bench deep-graph                  chain of 10 000 `+ 1`: time of one cascade
//   hy-bench fanout                      one outlet to 1000 inlets, a Float and a 1 MiB Array
//   hy-bench hub-diff                    Snapshot::diff, 5000 nodes, one node moved
//   hy-bench postcard                    codec: Snapshot of 5000 nodes, UiStates with a Waveform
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

#include <sched.h>

#include "hy/engine/engine.hpp"
#include "hy/engine/testing.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/protocol/codec.hpp"
#include "hy/sys/rt.hpp"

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

template <class T>
void keep(const T &v)
{
    asm volatile("" : : "g"(&v) : "memory"); // the optimiser must not drop the result
}

double percentile(std::vector<double> v, double pct)
{
    std::ranges::sort(v);
    if (v.empty())
        return 0.0;
    const auto i = static_cast<std::size_t>(std::ceil(pct / 100.0 * static_cast<double>(v.size())));
    return v[std::min(v.size() - 1, i == 0 ? 0 : i - 1)];
}

/// Calls `f` in batches of 16 for at least `min`; returns (calls, seconds).
template <class F>
std::pair<std::uint64_t, double> run_for(std::chrono::milliseconds min, F &&f)
{
    const auto t0 = clock_type::now();
    std::uint64_t n = 0;
    for (;;) {
        for (int i = 0; i < 16; ++i)
            f();
        n += 16;
        const auto el = clock_type::now() - t0;
        if (el >= min)
            return {n, std::chrono::duration<double>(el).count()};
    }
}

/// A loaded patch of `n` `+ 1` in a chain (as the oracle builds it); returns the engine, head
/// and tail.
struct Chain
{
    std::unique_ptr<Engine> e;
    NodeId head, tail;
};

Chain chain_engine(std::size_t n)
{
    Patch patch;
    std::vector<NodeId> ids;
    for (std::size_t i = 0; i < n; ++i)
        ids.push_back(patch.graph.add_node(NodeDef("+", {Value::from(1)})));
    for (std::size_t i = 1; i < n; ++i)
        if (!patch.graph.connect(PortRef{ids[i - 1], 0}, PortRef{ids[i], 0}))
            std::abort();
    auto e = std::make_unique<Engine>(nodes_std::make_registry(), ClockMode::Virtual);
    if (!e->load(std::move(patch)).problems.empty())
        std::abort();
    return {std::move(e), ids.front(), ids.back()};
}

int deep_graph()
{
    constexpr std::size_t len = 10'000;
    {
        Chain c = chain_engine(len);
        const auto probe = testing::probe(*c.e, c.tail, 0);
        c.e->send(PortRef{c.head, 0}, Value::from(0.0));
        if (probe.values() != std::vector<Value>{Value::from(static_cast<double>(len))}) {
            std::fputs("the chain computes a wrong result\n", stderr);
            return 1;
        }
    }
    Chain c = chain_engine(len);
    const PortRef to{c.head, 0};
    auto t0 = clock_type::now();
    c.e->send(to, Value::from(0.0));
    const double first = std::chrono::duration<double, std::milli>(clock_type::now() - t0).count();
    for (int i = 0; i < 30; ++i)
        c.e->send(to, Value::from(static_cast<double>(i)));
    std::vector<double> ms;
    for (int i = 0; i < 400; ++i) {
        t0 = clock_type::now();
        c.e->send(to, Value::from(static_cast<double>(i)));
        ms.push_back(std::chrono::duration<double, std::milli>(clock_type::now() - t0).count());
    }
    if (c.e->metrics().aborted_cascades != 0)
        return 1;
    std::printf("bench_deep_graph: %zu `+ 1` in a chain; time of one cascade, 400 cascades\n", len);
    std::printf("  cascade_ms_median %.3f  p95 %.3f  max %.3f  first %.3f\n", median(ms),
                percentile(ms, 95), *std::ranges::max_element(ms), first);
    return 0;
}

class Src final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value v) override { ctx.emit(0, std::move(v)); }
};

const void *data_ptr(const Value &v)
{
    const Array *a = v.get_if<Array>();
    if (!a || a->kind() != Array::Kind::F64)
        return nullptr;
    return std::get<std::vector<double>>(a->data()).data();
}

class Sink final : public Node
{
public:
    explicit Sink(std::vector<const void *> *seen)
        : seen_(seen)
    {}
    void on_input(Ctx &, std::size_t, Value v) override
    {
        if (seen_)
            seen_->push_back(data_ptr(v));
        last_ = std::move(v);
    }

private:
    std::vector<const void *> *seen_;
    std::optional<Value> last_;
};

std::unique_ptr<Engine> fanout_engine(std::size_t targets, std::vector<const void *> *seen,
                                      NodeId &src)
{
    Registry r;
    r.add(NodeDoc("bench.src", "bench", "forwards"), [](std::span<const Value>, const Attrs &) {
        return std::expected<Instance, std::string>(Instance::make<Src>(
            Ports().hot("in", PortType::Any, "").outlet("out", PortType::Any, "")));
    });
    r.add(NodeDoc("bench.sink", "bench", "keeps"), [seen](std::span<const Value>, const Attrs &) {
        return std::expected<Instance, std::string>(
            Instance::make<Sink>(Ports().hot("in", PortType::Any, ""), seen));
    });
    Patch patch;
    src = patch.graph.add_node(NodeDef("bench.src"));
    for (std::size_t i = 0; i < targets; ++i) {
        const NodeId t = patch.graph.add_node(NodeDef("bench.sink"));
        if (!patch.graph.connect(PortRef{src, 0}, PortRef{t, 0}))
            std::abort();
    }
    auto e = std::make_unique<Engine>(std::move(r), ClockMode::Virtual);
    if (!e->load(std::move(patch)).problems.empty())
        std::abort();
    return e;
}

int fanout()
{
    constexpr std::size_t targets = 1000;
    const Value heavy = Value::array(Array::f64(std::vector<double>(131'072, 0.5))); // 1 MiB
    const void *heavy_ptr = data_ptr(heavy);
    std::vector<const void *> seen;
    {
        NodeId src;
        auto e = fanout_engine(targets, &seen, src);
        e->send(PortRef{src, 0}, heavy);
    }
    if (seen.size() != targets)
        return 1;
    const auto copies = std::ranges::count_if(seen, [&](const void *p) { return p != heavy_ptr; });

    NodeId src;
    auto e = fanout_engine(targets, nullptr, src);
    const PortRef to{src, 0};
    const auto time = [&](const Value &v) {
        run_for(std::chrono::milliseconds(300), [&] { e->send(to, v); });
        const auto d0 = e->metrics().deliveries;
        const auto [n, secs] = run_for(std::chrono::seconds(1), [&] { e->send(to, v); });
        const auto deliveries = static_cast<double>(e->metrics().deliveries - d0);
        return std::pair{secs * 1e6 / static_cast<double>(n), deliveries / secs};
    };
    const Value light = Value::from(1.0);
    std::vector<double> light_us, heavy_us, heavy_rate;
    for (int s = 0; s < 7; ++s) {
        light_us.push_back(time(light).first);
        const auto [us, rate] = time(heavy);
        heavy_us.push_back(us);
        heavy_rate.push_back(rate);
    }
    std::printf("bench_fanout: one outlet to %zu inlets; Float and an Array of 131072 f64\n",
                targets);
    std::printf("  light_us_per_cascade %.2f  heavy_us_per_cascade %.2f  heavy_deliveries_per_s "
                "%.0f\n  heavy_over_light %.4f  array_copies %lld\n",
                median(light_us), median(heavy_us), median(heavy_rate),
                median(heavy_us) / median(light_us), static_cast<long long>(copies));
    return 0;
}

/// Nanoseconds per call of `f`: 9 samples of about 200 ms each (the oracle's method).
template <class F>
std::vector<double> time_us(F &&f)
{
    for (int i = 0; i < 3; ++i)
        f();
    auto t0 = clock_type::now();
    f();
    const auto one = std::max<std::int64_t>(
        1, std::chrono::duration_cast<std::chrono::nanoseconds>(clock_type::now() - t0).count());
    const std::int64_t batch = std::max<std::int64_t>(1, 200'000'000 / one);
    std::vector<double> out;
    for (int s = 0; s < 9; ++s) {
        t0 = clock_type::now();
        for (std::int64_t i = 0; i < batch; ++i)
            f();
        out.push_back(std::chrono::duration<double, std::micro>(clock_type::now() - t0).count() /
                      static_cast<double>(batch));
    }
    return out;
}

protocol::Snapshot chain_snapshot(std::size_t n)
{
    Chain c = chain_engine(n);
    const hub::Hub h(hub::HubConfig{".", "bench", false}, *c.e);
    return h.snapshot(*c.e);
}

int hub_diff()
{
    constexpr std::size_t nodes = 5000;
    const protocol::Snapshot old = chain_snapshot(nodes);
    protocol::Snapshot next = old;
    next.revision += 1;
    next.nodes[nodes / 2].pos = {123.0f, 456.0f};
    const auto d = old.diff(next);
    if (!d || d->upserted.size() != 1 || !d->removed.empty() || d->connections || old.diff(old))
        return 1;
    const auto t = time_us([&] { keep(old.diff(next)); });
    std::printf("bench_hub_diff: Snapshot::diff, %zu nodes (%zu connections), one node moved\n",
                nodes, old.connections.size());
    std::printf("  diff_us median %.1f\n", median(t));
    return 0;
}

int postcard()
{
    constexpr std::size_t nodes = 5000;
    const protocol::ServerMsg snap = chain_snapshot(nodes);
    const auto snap_bytes = protocol::encode(snap);
    if (protocol::decode_server(snap_bytes) != snap)
        return 1;
    std::vector<double> samples(100'000);
    for (std::size_t i = 0; i < samples.size(); ++i)
        samples[i] = std::sin(static_cast<double>(i) * 0.01);
    const protocol::ServerMsg ui = protocol::UiStates{
        {{NodeId{1}, Value::waveform(Waveform{Timestamp{0}, 1e-4, Symbol::intern("V"),
                                              Array::f64(std::move(samples))})}}};
    const auto ui_bytes = protocol::encode(ui);
    if (protocol::decode_server(ui_bytes) != ui)
        return 1;
    const auto se = time_us([&] { keep(protocol::encode(snap)); });
    const auto sd = time_us([&] { keep(protocol::decode_server(snap_bytes)); });
    const auto we = time_us([&] { keep(protocol::encode(ui)); });
    const auto wd = time_us([&] { keep(protocol::decode_server(ui_bytes)); });
    std::printf("bench_postcard: Snapshot of %zu nodes; UiStates with a Waveform of 100000 f64\n",
                nodes);
    std::printf("  snapshot_encode_us %.1f  snapshot_decode_us %.1f  snapshot_bytes %zu\n",
                median(se), median(sd), snap_bytes.size());
    std::printf("  waveform_encode_us %.2f  waveform_decode_us %.2f  waveform_bytes %zu\n",
                median(we), median(wd), ui_bytes.size());
    return 0;
}

int metro_jitter(double secs, int runs, int load, int rt_prio)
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
        if (rt_prio > 0) // X-47: this thread at SCHED_FIFO; the load and the timer stay normal
            if (const auto problem = sys::make_thread_realtime(rt_prio, std::nullopt))
                std::fprintf(stderr, "warning: %s\n", problem->c_str());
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
    std::printf("bench_metro_jitter (%s%s): mean_us median %.3f, max_us median %.1f\n",
                load ? "load" : "idle", rt_prio > 0 ? ", SCHED_FIFO" : "", median(means),
                median(maxes));
    if (rt_prio > 0) { // back to normal for the next benchmark
        sched_param sp{};
        ::sched_setscheduler(0, SCHED_OTHER, &sp);
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fputs("usage: hy-bench cascade-chain | deep-graph | fanout | hub-diff | postcard |\n"
                   "                metro-jitter [--secs S] [--runs N] [--load N] [--rt-prio N]\n",
                   stderr);
        return 2;
    }
    const std::string cmd = argv[1];
    if (cmd == "cascade-chain")
        return cascade_chain();
    if (cmd == "deep-graph")
        return deep_graph();
    if (cmd == "fanout")
        return fanout();
    if (cmd == "hub-diff")
        return hub_diff();
    if (cmd == "postcard")
        return postcard();
    if (cmd == "metro-jitter") {
        double secs = 30;
        int runs = 3, load = 0, rt_prio = 0;
        for (int i = 2; i + 1 < argc; i += 2) {
            if (!std::strcmp(argv[i], "--secs"))
                secs = std::atof(argv[i + 1]);
            else if (!std::strcmp(argv[i], "--runs"))
                runs = std::atoi(argv[i + 1]);
            else if (!std::strcmp(argv[i], "--load"))
                load = std::atoi(argv[i + 1]);
            else if (!std::strcmp(argv[i], "--rt-prio"))
                rt_prio = std::atoi(argv[i + 1]);
        }
        return metro_jitter(secs, runs, load, rt_prio);
    }
    std::fprintf(stderr, "unknown benchmark `%s`\n", cmd.c_str());
    return 2;
}
