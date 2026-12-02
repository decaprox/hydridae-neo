// Example plugin written against the C++ SDK (ADR-0014). Port of rust:crates/hy-plugin-example,
// plus nodes for what ABI v2 adds: host timers, on_attr, state, arrays and frames.
//
// Built twice: HY_EXAMPLE_VARIANT=2 makes a "newer version" for the reload test (0.2.0, scale adds
// one after multiplying, one more type).
#include <atomic>
#include <memory>
#include <thread>

#include "hy/plugin_sdk.hpp"

#ifndef HY_EXAMPLE_VARIANT
#define HY_EXAMPLE_VARIANT 1
#endif

using hy::Attrs;
using hy::Ports;
using hy::PortType;
using hy::Value;
using hy::plugin::Host;

namespace {

template <class T>
using Created = std::expected<std::pair<T, Ports>, std::string>;

/// `example.scale [factor=2]`: multiplies numbers; the right inlet sets the factor.
struct Scale
{
    double factor = 2.0;

    static Created<Scale> create(std::span<const Value> args, const Attrs &)
    {
        Scale s;
        if (!args.empty()) {
            const auto f = args[0].as_f64();
            if (!f)
                return std::unexpected("the factor must be a number");
            s.factor = *f;
        }
        return std::pair{s, Ports{}
                                .hot("in", PortType::Any, "a number")
                                .cold("factor", PortType::Number, "multiplier")
                                .outlet("out", PortType::Float, "in * factor")};
    }

    void on_input(Host &host, std::size_t inlet, const Value &v)
    {
        const auto x = v.as_f64();
        if (inlet == 0 && x)
            host.emit(0, *x * factor + (HY_EXAMPLE_VARIANT == 2 ? 1.0 : 0.0));
        else if (inlet == 1 && x)
            factor = *x;
        else
            host.error("expected a number, got `" + hy::to_string(v) + "`");
    }
};

/// `example.ticker [period-ms=100]`: a thread of the plugin counts and sends from the background.
/// A bang starts it, `0` stops it.
struct Ticker
{
    std::chrono::duration<double, std::milli> period{100.0};
    std::shared_ptr<std::atomic<bool>> stop_flag = std::make_shared<std::atomic<bool>>(false);
    std::thread thread;
    hy::plugin::AsyncEmitter emitter;

    Ticker() = default;
    Ticker(Ticker &&) = default;
    Ticker &operator=(Ticker &&) = default;
    ~Ticker() { stop(); } // the plugin's own threads must be gone before the node is

    static Created<Ticker> create(std::span<const Value> args, const Attrs &)
    {
        const double ms = args.empty() ? 100.0 : args[0].as_f64().value_or(100.0);
        if (ms < 1.0)
            return std::unexpected("the period must be at least 1 ms");
        Ticker t;
        t.period = std::chrono::duration<double, std::milli>(ms);
        return std::pair{std::move(t), Ports{}
                                           .hot("run", PortType::Any, "bang starts, 0 stops")
                                           .outlet("count", PortType::Int, "1, 2, 3 ...")};
    }

    void stop()
    {
        if (stop_flag) // null in a moved-from ticker
            stop_flag->store(true);
        if (thread.joinable())
            thread.join();
    }

    void on_start(Host &host)
    {
        emitter = host.async_emitter();
        host.set_status("stopped");
    }

    void on_input(Host &host, std::size_t, const Value &v)
    {
        stop();
        if (v.as_f64() == 0.0) {
            host.set_status("stopped");
            return;
        }
        stop_flag = std::make_shared<std::atomic<bool>>(false);
        thread = std::thread([stop = stop_flag, period = period, emitter = emitter] {
            std::int64_t n = 0;
            while (!stop->load()) {
                std::this_thread::sleep_for(period);
                if (stop->load() || !emitter.emit(0, ++n))
                    break;
            }
        });
        host.set_status("running");
    }
};

/// `example.panics`: throws on every input (the engine must survive it).
struct Panics
{
    static Created<Panics> create(std::span<const Value>, const Attrs &)
    {
        return std::pair{Panics{}, Ports{}.hot("in", PortType::Any, "")};
    }
    void on_input(Host &, std::size_t, const Value &)
    {
        throw std::runtime_error("this is what a bug looks like");
    }
};

/// `example.metro [period-ms=100]`: counts on the engine's timers (no thread). Bang starts, 0
/// stops.
struct Metro
{
    std::chrono::nanoseconds period{100'000'000};
    std::int64_t count = 0;
    std::uint64_t timer = 0;

    static Created<Metro> create(std::span<const Value> args, const Attrs &)
    {
        const double ms = args.empty() ? 100.0 : args[0].as_f64().value_or(100.0);
        if (ms <= 0)
            return std::unexpected("the period must be positive");
        Metro m;
        m.period = std::chrono::nanoseconds(static_cast<std::int64_t>(ms * 1e6));
        return std::pair{m, Ports{}
                                .hot("run", PortType::Any, "bang starts, 0 stops")
                                .outlet("count", PortType::Int, "1, 2, 3 ...")};
    }
    void on_input(Host &host, std::size_t, const Value &v)
    {
        host.cancel(timer);
        if (v.as_f64() == 0.0)
            return;
        timer = host.schedule(period, 1);
    }
    void on_timer(Host &host, std::uint64_t)
    {
        host.emit(0, ++count);
        timer = host.schedule(period, 1);
    }
};

/// `example.accum`: sums what it receives and sends the sum times `@scale`. The sum is its state:
/// it survives a change of arguments or a reload of the plugin. `@scale` applies in place.
struct Accum
{
    double sum = 0;
    double scale = 1;

    static Created<Accum> create(std::span<const Value>, const Attrs &attrs)
    {
        Accum a;
        if (const auto it = attrs.find("scale"); it != attrs.end())
            a.scale = it->second.as_f64().value_or(1.0);
        return std::pair{a, Ports{}
                                .hot("in", PortType::Number, "added to the sum")
                                .outlet("sum", PortType::Float, "sum * @scale")};
    }
    void on_input(Host &host, std::size_t, const Value &v)
    {
        sum += v.as_f64().value_or(0.0);
        host.emit(0, sum * scale);
    }
    bool on_attr(Host &, std::string_view name, const Value &v)
    {
        if (name != "scale")
            return false;
        scale = v.as_f64().value_or(1.0);
        return true;
    }
    std::optional<Value> save_state() { return Value::from(sum); }
    void load_state(Host &host, const Value &state)
    {
        sum = state.as_f64().value_or(0.0);
        host.post("restored sum " + hy::to_string(state));
    }
};

/// `example.stats`: an array in; a dict {mean min max n} out of the left outlet, the array doubled
/// (f64) out of the right one.
struct Stats
{
    static Created<Stats> create(std::span<const Value>, const Attrs &)
    {
        return std::pair{Stats{}, Ports{}
                                      .hot("in", PortType::Array, "numbers")
                                      .outlet("stats", PortType::Dict, "mean, min, max, n")
                                      .outlet("doubled", PortType::Array, "in * 2")};
    }
    void on_input(Host &host, std::size_t, const Value &v)
    {
        const hy::Array *a = v.get_if<hy::Array>();
        if (!a || a->size() == 0) {
            host.error("expected a non-empty array");
            return;
        }
        std::vector<double> doubled;
        double sum = 0, lo = *a->get_f64(0), hi = lo;
        for (std::size_t i = 0; i < a->size(); ++i) {
            const double x = *a->get_f64(i);
            sum += x;
            lo = std::min(lo, x);
            hi = std::max(hi, x);
            doubled.push_back(2 * x);
        }
        host.emit(1, Value::array(hy::Array::f64(std::move(doubled))));
        const auto n = static_cast<std::int64_t>(a->size());
        host.emit(0, Value::dict({{hy::Symbol::intern("mean"), Value::from(sum / double(n))},
                                  {hy::Symbol::intern("min"), Value::from(lo)},
                                  {hy::Symbol::intern("max"), Value::from(hi)},
                                  {hy::Symbol::intern("n"), Value::from(n)}}));
    }
};

/// `example.invert`: a Gray8 image in, its negative out.
struct Invert
{
    static Created<Invert> create(std::span<const Value>, const Attrs &)
    {
        return std::pair{Invert{}, Ports{}
                                       .hot("in", PortType::Image, "a gray8 frame")
                                       .outlet("out", PortType::Image, "the negative")};
    }
    void on_input(Host &host, std::size_t, const Value &v)
    {
        const hy::ImagePtr *img = v.get_if<hy::ImagePtr>();
        if (!img || !*img || (*img)->format != hy::PixelFormat::Gray8 || !(*img)->data) {
            host.error("expected a gray8 image");
            return;
        }
        hy::Image out = **img;
        auto bytes = *(*img)->data;
        for (auto &b : bytes)
            b = static_cast<std::uint8_t>(255 - b);
        out.data = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
        host.emit(0, Value::image(std::move(out)));
    }
};

#if HY_EXAMPLE_VARIANT == 2
/// Only in the newer version: `example.hello` sends "hello" on any input.
struct Hello
{
    static Created<Hello> create(std::span<const Value>, const Attrs &)
    {
        return std::pair{Hello{},
                         Ports{}.hot("in", PortType::Any, "").outlet("out", PortType::Symbol, "")};
    }
    void on_input(Host &host, std::size_t, const Value &) { host.emit(0, Value::symbol("hello")); }
};
#endif

} // namespace

#if HY_EXAMPLE_VARIANT == 2
HY_EXPORT_PLUGIN("example", "0.2.0",
                 (Scale, "example.scale", "example",
                  "Multiplies a number by a factor (and adds one).", "[factor=2]"),
                 (Ticker, "example.ticker", "example",
                  "Counts in a background thread of the plugin.", "[period-ms=100]"),
                 (Panics, "example.panics", "example",
                  "Throws on input, to show that plugins cannot take the engine down.", ""),
                 (Metro, "example.metro", "example", "Counts on the engine's timers.",
                  "[period-ms=100]"),
                 (Accum, "example.accum", "example", "Sums its input; the sum survives recreation.",
                  ""),
                 (Stats, "example.stats", "example", "Mean, min and max of an array.", ""),
                 (Invert, "example.invert", "example", "Negative of a gray8 frame.", ""),
                 (Hello, "example.hello", "example", "Says hello.", ""))
#else
HY_EXPORT_PLUGIN(
    "example", "0.1.0",
    (Scale, "example.scale", "example", "Multiplies a number by a factor.", "[factor=2]"),
    (Ticker, "example.ticker", "example", "Counts in a background thread of the plugin.",
     "[period-ms=100]"),
    (Panics, "example.panics", "example",
     "Throws on input, to show that plugins cannot take the engine down.", ""),
    (Metro, "example.metro", "example", "Counts on the engine's timers.", "[period-ms=100]"),
    (Accum, "example.accum", "example", "Sums its input; the sum survives recreation.", ""),
    (Stats, "example.stats", "example", "Mean, min and max of an array.", ""),
    (Invert, "example.invert", "example", "Negative of a gray8 frame.", ""))
#endif
