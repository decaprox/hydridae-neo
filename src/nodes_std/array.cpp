// Arrays and waveforms: `array.*`, `waveform`, and buffering (`collect`, `ring`)
// (05-nodes §4.7; rust:crates/hy-nodes-std/src/array.rs).
#define POCKETFFT_NO_MULTITHREADING
#include <algorithm>
#include <cmath>
#include <complex>
#include <deque>
#include <functional>
#include <numbers>

#include <pocketfft_hdronly.h>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/nodes_std/port_help.hpp"
#include "signal.hpp"

namespace hy::nodes_std {
namespace {

using Result = std::expected<void, std::string>;
using Op =
    std::function<Result(Ctx &, std::vector<double>, std::optional<Meta>, std::span<const double>)>;

/// Rust `f64 as i64` / `as usize`: saturating, NaN -> 0.
std::int64_t as_i64(double x)
{
    return Value::from(x).to_i64_lossy();
}
std::size_t as_usize(double x)
{
    return static_cast<std::size_t>(std::max<std::int64_t>(as_i64(x), 0));
}

/// Generic array node: the left inlet takes an array/waveform/numeric list, the other inlets are
/// numeric parameters (cold). `op` emits the results.
class ArrayOp final : public Node
{
public:
    ArrayOp(std::vector<double> params, Op op)
        : params_(std::move(params))
        , op_(std::move(op))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet > 0) {
            if (const auto x = value.as_f64())
                params_[inlet - 1] = *x;
            else
                ctx.error("parameter must be a number, got " + quoted(value));
            return;
        }
        std::pair<std::vector<double>, std::optional<Meta>> data;
        if (value == Value::bang()) {
            if (!last_)
                return;
            data = *last_;
        } else if (auto s = samples(value)) {
            data = std::move(*s);
        } else {
            ctx.error("expected an array, waveform or list of numbers, got " +
                      std::string(value.type_name()));
            return;
        }
        last_ = data;
        if (auto r = op_(ctx, std::move(data.first), std::move(data.second), params_))
            ctx.clear_error();
        else
            ctx.error(r.error());
    }

private:
    std::vector<double> params_;
    std::optional<std::pair<std::vector<double>, std::optional<Meta>>> last_;
    Op op_;
};

Instance array_node(std::vector<double> params, std::initializer_list<const char *> names,
                    std::initializer_list<std::pair<const char *, PortType>> outlets, Op op)
{
    Ports p =
        Ports().hot("array", PortType::Any, "array, waveform or list of numbers; bang repeats");
    for (const char *n : names)
        p = p.cold(n, PortType::Number, port_help(n));
    for (const auto &[n, t] : outlets)
        p = p.outlet(n, t, port_help(n));
    return Instance::make<ArrayOp>(std::move(p), std::move(params), std::move(op));
}

std::expected<double, std::string> arg(std::span<const Value> args, std::size_t i, double fallback)
{
    if (i >= args.size())
        return fallback;
    if (const auto x = args[i].as_f64())
        return *x;
    return std::unexpected("argument " + std::to_string(i + 1) + " must be a number, got " +
                           quoted(args[i]));
}

/// A possibly negative index resolved against `len`: clamp(i < 0 ? len + i : i, 0, len).
std::size_t index_of(double i, std::size_t len)
{
    const std::int64_t k = as_i64(i);
    const auto len_i = static_cast<std::int64_t>(len);
    return static_cast<std::size_t>(std::clamp<std::int64_t>(k < 0 ? len_i + k : k, 0, len_i));
}

std::expected<std::vector<double>, std::string> make_window(std::string_view kind, std::size_t n)
{
    constexpr double pi = std::numbers::pi;
    const double m = static_cast<double>(std::max<std::size_t>(n, 2) - 1);
    std::function<double(double)> f;
    if (kind == "none" || kind == "rect")
        f = [](double) { return 1.0; };
    else if (kind == "hann")
        f = [m](double i) { return 0.5 - 0.5 * std::cos(2.0 * pi * i / m); };
    else if (kind == "hamming")
        f = [m](double i) { return 0.54 - 0.46 * std::cos(2.0 * pi * i / m); };
    else if (kind == "blackman")
        f = [m](double i) {
            return 0.42 - 0.5 * std::cos(2.0 * pi * i / m) + 0.08 * std::cos(4.0 * pi * i / m);
        };
    else
        return std::unexpected("unknown window `" + std::string(kind) +
                               "` (none, hann, hamming, blackman)");
    std::vector<double> w;
    w.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
        w.push_back(f(static_cast<double>(i)));
    return w;
}

/// Amplitude spectrum of a real signal: n/2 + 1 bins, scaled so that a sine of amplitude A gives A.
std::vector<double> spectrum(std::span<const double> x, std::span<const double> win)
{
    const std::size_t n = x.size();
    double sum = 0.0;
    for (const double w : win)
        sum += w;
    const double gain = std::fmax(sum, std::numeric_limits<double>::epsilon());
    std::vector<double> in(n);
    for (std::size_t i = 0; i < n; ++i)
        in[i] = x[i] * win[i];
    std::vector<std::complex<double>> out(n / 2 + 1);
    pocketfft::r2c<double>({n}, {static_cast<std::ptrdiff_t>(sizeof(double))},
                           {static_cast<std::ptrdiff_t>(sizeof(std::complex<double>))}, 0, true,
                           in.data(), out.data(), 1.0);
    std::vector<double> amp;
    amp.reserve(out.size());
    for (std::size_t k = 0; k < out.size(); ++k) {
        const double a = std::abs(out[k]) / gain;
        amp.push_back(k == 0 || (n % 2 == 0 && k == n / 2) ? a : 2.0 * a);
    }
    return amp;
}

struct Stats
{
    double mean, rms, min, max, std;
};

Stats stats_of(std::span<const double> x)
{
    const double n = static_cast<double>(std::max<std::size_t>(x.size(), 1));
    double sum = 0.0, sq = 0.0, lo = INFINITY, hi = -INFINITY;
    for (const double v : x) {
        sum += v;
        sq += v * v;
        lo = std::fmin(lo, v);
        hi = std::fmax(hi, v);
    }
    const double mean = sum / n;
    double dev = 0.0;
    for (const double v : x)
        dev += (v - mean) * (v - mean);
    return {mean, std::sqrt(sq / n), lo, hi, std::sqrt(dev / n)};
}

/// Local maxima above `threshold`, at least `distance` samples apart (higher peaks win).
std::vector<std::size_t> find_peaks(std::span<const double> x, double threshold,
                                    std::size_t distance)
{
    std::vector<std::size_t> cand;
    for (std::size_t i = 1; i + 1 < x.size(); ++i)
        if (x[i] >= threshold && x[i] > x[i - 1] && x[i] >= x[i + 1])
            cand.push_back(i);
    std::ranges::stable_sort(
        cand, [&x](std::size_t a, std::size_t b) { return std::strong_order(x[b], x[a]) < 0; });
    std::vector<std::size_t> taken;
    for (const std::size_t i : cand) {
        const bool far = std::ranges::all_of(taken, [&](std::size_t t) {
            return (t > i ? t - i : i - t) >= std::max<std::size_t>(distance, 1);
        });
        if (far)
            taken.push_back(i);
    }
    std::ranges::sort(taken);
    return taken;
}

std::optional<Meta> shift(const std::optional<Meta> &meta, std::size_t n_samples)
{
    if (!meta)
        return std::nullopt;
    Meta m = *meta;
    const double ns = static_cast<double>(n_samples) * m.dt * 1e9;
    const std::uint64_t u =
        ns <= 0 || std::isnan(ns)
            ? 0
            : (ns >= 1.8446744073709552e19 ? UINT64_MAX : static_cast<std::uint64_t>(ns));
    m.t0 = m.t0.add_nanos(static_cast<std::int64_t>(std::min<std::uint64_t>(u, INT64_MAX)));
    return m;
}

std::optional<Symbol> unit_attr(const Attrs &attrs)
{
    const auto it = attrs.find("unit");
    return it == attrs.end() ? std::nullopt : std::optional(Symbol::intern(to_string(it->second)));
}

// ----------------------------------------------------------------------------------- buffering

/// Rust `Duration::as_secs_f64`: whole seconds plus the nanoseconds as a fraction.
double as_secs_f64(std::chrono::nanoseconds d)
{
    const std::int64_t ns = d.count();
    return static_cast<double>(ns / 1'000'000'000) + static_cast<double>(ns % 1'000'000'000) / 1e9;
}

/// Collects N numbers into a waveform (dt = mean interval of arrival); `@hop` for overlap.
class Collect final : public Node
{
public:
    Collect(std::size_t n, std::size_t hop, std::optional<Symbol> unit)
        : n_(n)
        , hop_(hop)
        , unit_(unit)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (const Symbol *s = value.get_if<Symbol>(); s && s->view() == "clear") {
            buf_.clear();
            return;
        }
        const auto x = value.as_f64();
        if (!x) {
            ctx.error("expected a number, got " + quoted(value));
            return;
        }
        if (buf_.empty())
            first_wall_ = ctx.wall_time();
        buf_.emplace_back(ctx.now(), *x);
        if (buf_.size() < n_)
            return;
        const Time t_first = buf_[0].first, t_last = buf_[n_ - 1].first;
        const double dt =
            n_ > 1 ? as_secs_f64(t_last - t_first) / static_cast<double>(n_ - 1) : 0.0;
        std::vector<double> samples;
        for (std::size_t i = 0; i < n_; ++i)
            samples.push_back(buf_[i].second);
        const Meta meta{first_wall_.value_or(Timestamp{}), dt, unit_};
        for (std::size_t i = 0, k = std::min(hop_, buf_.size()); i < k; ++i)
            buf_.pop_front();
        first_wall_ = buf_.empty() ? std::nullopt : std::optional(ctx.wall_time());
        ctx.emit(0, to_value(std::move(samples), meta));
    }

private:
    std::size_t n_, hop_;
    std::deque<std::pair<Time, double>> buf_;
    std::optional<Timestamp> first_wall_;
    std::optional<Symbol> unit_;
};

/// Keeps the last N numbers; a bang outputs them as an array (oldest first).
class Ring final : public Node
{
public:
    explicit Ring(std::size_t n)
        : n_(n)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (value == Value::bang()) {
            ctx.emit(0, to_value(std::vector<double>(buf_.begin(), buf_.end()), std::nullopt));
        } else if (const Symbol *s = value.get_if<Symbol>(); s && s->view() == "clear") {
            buf_.clear();
        } else if (const auto x = value.as_f64()) {
            buf_.push_back(*x);
            while (buf_.size() > n_)
                buf_.pop_front();
        } else {
            ctx.error("expected a number, bang or clear, got " + quoted(value));
        }
    }

private:
    std::size_t n_;
    std::deque<double> buf_;
};

} // namespace

void register_array(Registry &r)
{
    using Created = std::expected<Instance, std::string>;
    const auto doc = [](std::string_view n, std::string_view d, std::string_view a) {
        return NodeDoc(n, "array", d).with_args(a);
    };
    const PortType f = PortType::Float, any = PortType::Any;

    r.add(doc("array.len", "Number of samples.", ""),
          [](std::span<const Value>, const Attrs &) -> Created {
              return array_node({}, {}, {{"len", PortType::Int}},
                                [](Ctx &ctx, std::vector<double> x, std::optional<Meta>,
                                   std::span<const double>) -> Result {
                                    ctx.emit(0, Value::from(static_cast<std::int64_t>(x.size())));
                                    return {};
                                });
          });
    r.add(doc("array.get", "Sample at index (negative counts from the end).", "<index>"),
          [f](std::span<const Value> args, const Attrs &) -> Created {
              const auto i = arg(args, 0, 0.0);
              if (!i)
                  return std::unexpected(i.error());
              return array_node({*i}, {"index"}, {{"value", f}},
                                [](Ctx &ctx, std::vector<double> x, std::optional<Meta>,
                                   std::span<const double> p) -> Result {
                                    const std::int64_t k = as_i64(p[0]);
                                    std::optional<std::size_t> idx;
                                    if (k < 0) {
                                        const std::uint64_t mag = 0 - static_cast<std::uint64_t>(k);
                                        if (mag <= x.size())
                                            idx = x.size() - static_cast<std::size_t>(mag);
                                    } else {
                                        idx = static_cast<std::size_t>(k);
                                    }
                                    if (idx && *idx < x.size()) {
                                        ctx.emit(0, Value::from(x[*idx]));
                                        return {};
                                    }
                                    return std::unexpected("index " + std::to_string(k) +
                                                           " out of range (length " +
                                                           std::to_string(x.size()) + ")");
                                });
          });
    r.add(doc("array.slice",
              "Samples [start, end); negative indices count from the end. Waveforms keep their "
              "time base.",
              "<start> [end]"),
          [any](std::span<const Value> args, const Attrs &) -> Created {
              const auto start = arg(args, 0, 0.0);
              if (!start)
                  return std::unexpected(start.error());
              double end = INFINITY;
              if (args.size() > 1) {
                  const auto e = arg(args, 1, 0.0);
                  if (!e)
                      return std::unexpected(e.error());
                  end = *e;
              }
              return array_node(
                  {*start, end}, {"start", "end"}, {{"out", any}},
                  [](Ctx &ctx, std::vector<double> x, std::optional<Meta> m,
                     std::span<const double> p) -> Result {
                      const std::size_t a = index_of(p[0], x.size());
                      const std::size_t b =
                          std::max(std::isinf(p[1]) ? x.size() : index_of(p[1], x.size()), a);
                      ctx.emit(0, to_value(std::vector<double>(
                                               x.begin() + static_cast<std::ptrdiff_t>(a),
                                               x.begin() + static_cast<std::ptrdiff_t>(b)),
                                           shift(m, a)));
                      return {};
                  });
          });
    r.add(doc("array.resample", "Linear interpolation to N samples (waveform dt is adjusted).",
              "<N>"),
          [any](std::span<const Value> args, const Attrs &) -> Created {
              const auto count = arg(args, 0, 100.0);
              if (!count)
                  return std::unexpected(count.error());
              return array_node({*count}, {"N"}, {{"out", any}},
                                [](Ctx &ctx, std::vector<double> x, std::optional<Meta> m,
                                   std::span<const double> p) -> Result {
                                    const std::size_t n = as_usize(std::fmax(p[0], 1.0));
                                    if (x.empty())
                                        return std::unexpected("empty array");
                                    const double ratio = n > 1 ? static_cast<double>(x.size() - 1) /
                                                                     static_cast<double>(n - 1)
                                                               : 0.0;
                                    std::vector<double> out;
                                    out.reserve(n);
                                    for (std::size_t i = 0; i < n; ++i) {
                                        const double pos = static_cast<double>(i) * ratio;
                                        const std::size_t k = as_usize(std::floor(pos));
                                        const double t = pos - static_cast<double>(k);
                                        const double a = x[std::min(k, x.size() - 1)];
                                        const double b = x[std::min(k + 1, x.size() - 1)];
                                        out.push_back(a + (b - a) * t);
                                    }
                                    if (m)
                                        m->dt = m->dt * ratio;
                                    ctx.emit(0, to_value(std::move(out), m));
                                    return {};
                                });
          });
    r.add(doc("array.fft",
              "Amplitude spectrum (n/2+1 bins; a sine of amplitude A gives A). For a waveform the "
              "output is "
              "a waveform over frequency: dt = Hz per bin. @window none|hann|hamming|blackman "
              "(default "
              "hann), @db.",
              "[@window hann] [@db]"),
          [any](std::span<const Value>, const Attrs &attrs) -> Created {
              const auto w = attrs.find("window");
              const std::string kind = w == attrs.end() ? "hann" : to_string(w->second);
              if (const auto ok = make_window(kind, 4); !ok)
                  return std::unexpected(ok.error()); // validate
              const auto d = attrs.find("db");
              const bool db = d != attrs.end() && d->second.is_truthy();
              return array_node(
                  {}, {}, {{"spectrum", any}},
                  [kind, db](Ctx &ctx, std::vector<double> x, std::optional<Meta> m,
                             std::span<const double>) -> Result {
                      if (x.size() < 2)
                          return std::unexpected("need at least 2 samples");
                      const auto win = make_window(kind, x.size());
                      if (!win)
                          return std::unexpected(win.error());
                      std::vector<double> s = spectrum(x, *win);
                      if (db)
                          for (double &v : s)
                              v = 20.0 * std::log10(std::fmax(v, 1e-300));
                      std::optional<Meta> meta;
                      if (m)
                          meta = Meta{Timestamp{0}, 1.0 / (static_cast<double>(x.size()) * m->dt),
                                      db ? std::optional(Symbol::intern("dB")) : m->unit};
                      ctx.emit(0, to_value(std::move(s), meta));
                      return {};
                  });
          });
    r.add(doc("array.stats",
              "Mean, RMS, min, max and standard deviation of all samples (right to left).", ""),
          [f](std::span<const Value>, const Attrs &) -> Created {
              return array_node({}, {},
                                {{"mean", f}, {"rms", f}, {"min", f}, {"max", f}, {"std", f}},
                                [](Ctx &ctx, std::vector<double> x, std::optional<Meta>,
                                   std::span<const double>) -> Result {
                                    if (x.empty())
                                        return std::unexpected("empty array");
                                    const Stats s = stats_of(x);
                                    const double v[] = {s.mean, s.rms, s.min, s.max, s.std};
                                    for (std::size_t i = 5; i-- > 0;)
                                        ctx.emit(i, Value::from(v[i]));
                                    return {};
                                });
          });
    struct CalcDef
    {
        const char *name;
        bool integrate;
        const char *desc;
    };
    for (const CalcDef d :
         {CalcDef{"array.integ", true,
                  "Cumulative integral (trapezoid); uses the waveform dt, else 1."},
          CalcDef{"array.deriv", false,
                  "Derivative (central differences); uses the waveform dt, else 1."}}) {
        r.add(doc(d.name, d.desc, ""), [d](std::span<const Value>, const Attrs &) -> Created {
            return array_node(
                {}, {}, {{"out", PortType::Any}},
                [integrate = d.integrate](Ctx &ctx, std::vector<double> x, std::optional<Meta> m,
                                          std::span<const double>) -> Result {
                    const double dt = m ? m->dt : 1.0;
                    const std::size_t n = x.size();
                    std::vector<double> out;
                    if (integrate) {
                        double acc = 0.0;
                        for (std::size_t i = 0; i < n; ++i) {
                            if (i > 0)
                                acc += (x[i] + x[i - 1]) / 2.0 * dt;
                            out.push_back(acc);
                        }
                    } else if (n < 2) {
                        out.assign(n, 0.0);
                    } else {
                        for (std::size_t i = 0; i < n; ++i) {
                            const std::size_t a = i > 0 ? i - 1 : 0, b = std::min(i + 1, n - 1);
                            out.push_back((x[b] - x[a]) / (static_cast<double>(b - a) * dt));
                        }
                    }
                    ctx.emit(0, to_value(std::move(out), m));
                    return {};
                });
        });
    }
    r.add(doc("array.peaks",
              "Local maxima above @threshold, at least @distance samples apart. Outputs positions "
              "(time for "
              "waveforms, else index) and values.",
              "[@threshold x] [@distance n]"),
          [any](std::span<const Value>, const Attrs &attrs) -> Created {
              const auto t = attrs.find("threshold");
              const double threshold =
                  t == attrs.end() ? -INFINITY : t->second.as_f64().value_or(-INFINITY);
              const auto dist = attrs.find("distance");
              const std::size_t distance = as_usize(
                  std::fmax(dist == attrs.end() ? 1.0 : dist->second.as_f64().value_or(1.0), 1.0));
              return array_node({}, {}, {{"positions", any}, {"values", any}},
                                [threshold, distance](Ctx &ctx, std::vector<double> x,
                                                      std::optional<Meta> m,
                                                      std::span<const double>) -> Result {
                                    const auto idx = find_peaks(x, threshold, distance);
                                    std::vector<double> vals, pos;
                                    for (const std::size_t i : idx) {
                                        vals.push_back(x[i]);
                                        pos.push_back(m ? static_cast<double>(i) * m->dt
                                                        : static_cast<double>(i));
                                    }
                                    ctx.emit(1, to_value(std::move(vals), std::nullopt));
                                    ctx.emit(0, to_value(std::move(pos), std::nullopt));
                                    return {};
                                });
          });
    r.add(doc("array.tolist", "Converts an array or waveform to a list of numbers.", ""),
          [](std::span<const Value>, const Attrs &) -> Created {
              return array_node({}, {}, {{"list", PortType::List}},
                                [](Ctx &ctx, std::vector<double> x, std::optional<Meta>,
                                   std::span<const double>) -> Result {
                                    std::vector<Value> items;
                                    for (const double v : x)
                                        items.push_back(Value::from(v));
                                    ctx.emit(0, Value::list(std::move(items)));
                                    return {};
                                });
          });
    r.add(doc("array.from", "Converts a list of numbers (or a waveform) to an array.", ""),
          [](std::span<const Value>, const Attrs &) -> Created {
              return array_node({}, {}, {{"array", PortType::Array}},
                                [](Ctx &ctx, std::vector<double> x, std::optional<Meta>,
                                   std::span<const double>) -> Result {
                                    ctx.emit(0, to_value(std::move(x), std::nullopt));
                                    return {};
                                });
          });
    r.add(doc("waveform",
              "Makes a waveform from an array or list: sample period dt in seconds, starting now. "
              "@unit",
              "<dt-seconds> [@unit V]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const auto dt = arg(args, 0, 1.0);
              if (!dt)
                  return std::unexpected(dt.error());
              const auto unit = unit_attr(attrs);
              return array_node(
                  {*dt}, {"dt"}, {{"waveform", PortType::Waveform}},
                  [unit](Ctx &ctx, std::vector<double> x, std::optional<Meta>,
                         std::span<const double> p) -> Result {
                      ctx.emit(0, to_value(std::move(x), Meta{ctx.wall_time(), p[0], unit}));
                      return {};
                  });
          });
    r.add(doc("collect",
              "Collects N numbers into a waveform (dt = mean arrival interval). @hop H outputs "
              "every H "
              "numbers (overlap). clear empties.",
              "<N> [@hop H] [@unit V]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const auto nn = arg(args, 0, 100.0);
              if (!nn)
                  return std::unexpected(nn.error());
              const std::size_t n = as_usize(std::fmax(*nn, 1.0));
              std::size_t hop = n;
              if (const auto h = attrs.find("hop"); h != attrs.end())
                  if (const auto x = h->second.as_f64())
                      hop = std::min(as_usize(std::fmax(*x, 1.0)), n);
              return Instance::make<Collect>(Ports()
                                                 .hot("in", PortType::Any, "number or clear")
                                                 .outlet("waveform", PortType::Waveform,
                                                         "the last N numbers with their time base"),
                                             n, hop, unit_attr(attrs));
          });
    r.add(doc("ring",
              "Keeps the last N numbers; bang outputs them as an array (oldest first). clear "
              "empties.",
              "<N>"),
          [](std::span<const Value> args, const Attrs &) -> Created {
              const auto nn = arg(args, 0, 100.0);
              if (!nn)
                  return std::unexpected(nn.error());
              return Instance::make<Ring>(
                  Ports()
                      .hot("in", PortType::Any, "number stores, bang outputs, clear empties")
                      .outlet("array", PortType::Array, "the last N numbers, oldest first"),
                  as_usize(std::fmax(*nn, 1.0)));
          });
}

} // namespace hy::nodes_std
