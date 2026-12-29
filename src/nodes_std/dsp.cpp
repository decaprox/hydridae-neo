// Math for value streams: `scale`, `clip`, windowed statistics, `ema`, `median`, `pid`, `line`,
// `random`, `deriv`, `integ` (05-nodes §4.3; rust:crates/hy-nodes-std/src/dsp.rs).
#include <algorithm>
#include <cmath>
#include <deque>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/nodes_std/port_help.hpp"
#include "signal.hpp"

namespace hy::nodes_std {
namespace {

using std::chrono::nanoseconds;

std::expected<double, std::string> num(std::span<const Value> args, std::size_t i, double fallback)
{
    if (i >= args.size())
        return fallback;
    if (const auto x = args[i].as_f64())
        return *x;
    return std::unexpected("argument " + std::to_string(i + 1) + " must be a number, got " +
                           quoted(args[i]));
}

bool is_msg(const Value &v, std::string_view name)
{
    const Symbol *s = v.get_if<Symbol>();
    return s && s->view() == name;
}

double secs(Time t)
{
    return t.as_millis_f64() / 1000.0;
}

/// Rust `f64 as i64`: saturating, NaN -> 0.
std::int64_t as_i64(double x)
{
    return Value::from(x).to_i64_lossy();
}

// ------------------------------------------------------------------------------ scale / clip

/// Maps numbers (or arrays element-wise) with a function of the node's parameters.
class Mapper final : public Node
{
public:
    using Fn = double (*)(std::span<const double>, double);
    Mapper(std::vector<double> params, Fn f)
        : params_(std::move(params))
        , f_(f)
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
        auto v = map_numeric(value, [this](double x) { return f_(params_, x); });
        if (v) {
            ctx.clear_error();
            ctx.emit(0, std::move(*v));
        } else {
            ctx.error("expected a number or array, got " + std::string(value.type_name()));
        }
    }

private:
    std::vector<double> params_;
    Fn f_;
};

double scale(std::span<const double> p, double x)
{
    const double a = p[0], b = p[1], c = p[2], d = p[3];
    const bool clip = p[4] != 0.0;
    double t = b == a ? 0.0 : (x - a) / (b - a);
    if (clip)
        t = std::clamp(t, 0.0, 1.0); // NaN stays NaN, like f64::clamp
    return c + t * (d - c);
}

double clip_fn(std::span<const double> p, double x)
{
    return std::fmin(std::fmax(x, p[0]), p[1]);
}

// ------------------------------------------------------------------- windowed statistics

enum class Stat { Mean, Rms, Std, Median, MinMax };

class Window final : public Node
{
public:
    Window(Stat stat, std::size_t n)
        : stat_(stat)
        , n_(n)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (const auto n = to_i64(value)) {
                n_ = static_cast<std::size_t>(std::max<std::int64_t>(*n, 1));
                while (buf_.size() > n_)
                    buf_.pop_front();
            }
            return;
        }
        if (is_msg(value, "clear") || is_msg(value, "reset")) {
            buf_.clear();
            return;
        }
        const auto x = value.as_f64();
        if (!x) {
            ctx.error("expected a number, got " + quoted(value));
            return;
        }
        buf_.push_back(*x);
        while (buf_.size() > n_)
            buf_.pop_front();
        const auto len = static_cast<double>(buf_.size());
        double sum = 0.0;
        for (const double v : buf_)
            sum += v;
        const double mean = sum / len;
        switch (stat_) {
        case Stat::Mean:
            ctx.emit(0, Value::from(mean));
            break;
        case Stat::Rms: {
            double s = 0.0;
            for (const double v : buf_)
                s += v * v;
            ctx.emit(0, Value::from(std::sqrt(s / len)));
            break;
        }
        case Stat::Std: {
            double s = 0.0;
            for (const double v : buf_)
                s += (v - mean) * (v - mean); // powi(2)
            ctx.emit(0, Value::from(std::sqrt(s / len)));
            break;
        }
        case Stat::Median: {
            std::vector<double> s(buf_.begin(), buf_.end());
            std::ranges::sort(s, [](double a, double b) { return std::strong_order(a, b) < 0; });
            const std::size_t m = s.size() / 2;
            ctx.emit(0, Value::from(s.size() % 2 == 1 ? s[m] : (s[m - 1] + s[m]) / 2.0));
            break;
        }
        case Stat::MinMax: {
            double lo = INFINITY, hi = -INFINITY;
            for (const double v : buf_) {
                lo = std::fmin(lo, v);
                hi = std::fmax(hi, v);
            }
            ctx.emit(1, Value::from(hi));
            ctx.emit(0, Value::from(lo));
            break;
        }
        }
    }

private:
    Stat stat_;
    std::size_t n_;
    std::deque<double> buf_;
};

// ------------------------------------------------------------------------------------- ema

class Ema final : public Node
{
public:
    explicit Ema(double alpha)
        : alpha_(alpha)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (const auto a = value.as_f64())
                alpha_ = std::clamp(*a, 0.0, 1.0);
            return;
        }
        if (is_msg(value, "clear") || is_msg(value, "reset")) {
            y_.reset();
            return;
        }
        const auto x = value.as_f64();
        if (!x) {
            ctx.error("expected a number, got " + quoted(value));
            return;
        }
        const double y = y_ ? *y_ + alpha_ * (*x - *y_) : *x;
        y_ = y;
        ctx.emit(0, Value::from(y));
    }

private:
    double alpha_;
    std::optional<double> y_;
};

// ------------------------------------------------------------------------------------- pid

/// PID controller. Left: measurement (hot), right: setpoint. `dt` is the logical time between
/// measurements. The integral is frozen while the output is saturated (anti-windup).
class Pid final : public Node
{
public:
    Pid(double kp, double ki, double kd, std::optional<double> min, std::optional<double> max)
        : kp_(kp)
        , ki_(ki)
        , kd_(kd)
        , min_(min)
        , max_(max)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (is_msg(value, "reset")) {
            integral_ = 0.0;
            last_.reset();
            return;
        }
        const auto x = value.as_f64();
        if (!x) {
            ctx.error("expected a number or reset, got " + quoted(value));
            return;
        }
        switch (inlet) {
        case 1:
            setpoint_ = *x;
            return;
        case 2:
            kp_ = *x;
            return;
        case 3:
            ki_ = *x;
            return;
        case 4:
            kd_ = *x;
            return;
        default:
            break;
        }
        const Time now = ctx.now();
        const double error = setpoint_ - *x;
        double dt = 0.0, derivative = 0.0;
        if (last_) {
            dt = secs(now) - secs(last_->first);
            derivative = dt > 0.0 ? (error - last_->second) / dt : 0.0;
        }
        const double candidate = integral_ + error * dt;
        const double raw = kp_ * error + ki_ * candidate + kd_ * derivative;
        const double out =
            std::fmin(std::fmax(raw, min_.value_or(-INFINITY)), max_.value_or(INFINITY));
        if (out == raw)
            integral_ = candidate; // only integrate when not saturated
        last_ = std::pair{now, error};
        ctx.emit(0, Value::from(out));
    }
    bool on_attr(Ctx &, std::string_view name, const Value &value) override
    {
        if (name == "min")
            min_ = value.as_f64();
        else if (name == "max")
            max_ = value.as_f64();
        else
            return name == "size" || name == "label";
        return true;
    }

private:
    double kp_, ki_, kd_, setpoint_ = 0.0;
    std::optional<double> min_, max_;
    double integral_ = 0.0;
    std::optional<std::pair<Time, double>> last_;
};

// ------------------------------------------------------------------------------------ line

/// Ramps to a target: `target time-ms` ramps, a single number jumps. Output every grain.
class Line final : public Node
{
public:
    Line(double value, nanoseconds grain)
        : value_(value)
        , from_(value)
        , target_(value)
        , grain_(grain)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (const auto ms = value.as_f64())
                grain_ = std::max(millis(*ms), nanoseconds(std::chrono::milliseconds(1)));
            return;
        }
        cancel(ctx);
        if (is_msg(value, "stop"))
            return;
        std::optional<double> target, ms;
        if (const auto *l = value.get_if<ListPtr>(); l && (*l)->size() == 2) {
            target = (**l)[0].as_f64();
            ms = (**l)[1].as_f64();
        } else {
            target = value.as_f64();
            ms = 0.0;
        }
        if (!target || !ms) {
            ctx.error("expected `target time-ms` or a number, got " + quoted(value));
            return;
        }
        from_ = value_;
        target_ = *target;
        start_ = ctx.now();
        duration_ = millis(*ms);
        tick(ctx);
    }
    void on_timer(Ctx &ctx, std::uint64_t) override { tick(ctx); }

private:
    void cancel(Ctx &ctx)
    {
        if (timer_) {
            ctx.cancel(*timer_);
            timer_.reset();
        }
    }
    void tick(Ctx &ctx)
    {
        const nanoseconds elapsed = ctx.now() - start_;
        if (elapsed >= duration_) {
            value_ = target_;
            timer_.reset();
        } else {
            const double t =
                static_cast<double>(elapsed.count()) / static_cast<double>(duration_.count());
            value_ = from_ + (target_ - from_) * t;
            timer_ = ctx.schedule_in(grain_, 0);
        }
        ctx.emit(0, Value::from(value_));
    }

    double value_, from_, target_;
    Time start_;
    nanoseconds duration_{0}, grain_;
    std::optional<TimerId> timer_;
};

// ---------------------------------------------------------------------------------- random

/// xorshift64* - small, fast, good enough for test signals.
class Random final : public Node
{
public:
    Random(std::uint64_t seed, double lo, double hi, bool as_int)
        : state_(seed)
        , lo_(lo)
        , hi_(hi)
        , int_(as_int)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (const auto *l = value.get_if<ListPtr>();
            l && (*l)->size() == 2 && is_msg((**l)[0], "seed")) {
            const std::int64_t n = to_i64((**l)[1]).value_or(1);
            const std::uint64_t mag =
                n < 0 ? 0 - static_cast<std::uint64_t>(n) : static_cast<std::uint64_t>(n);
            state_ = std::max<std::uint64_t>(mag, 1);
            return;
        }
        if (inlet > 0) {
            if (const auto x = value.as_f64())
                (inlet == 1 ? lo_ : hi_) = *x;
            return;
        }
        const double x = lo_ + next() * (hi_ - lo_);
        if (int_)
            ctx.emit(0, Value::from(as_i64(std::floor(x))));
        else
            ctx.emit(0, Value::from(x));
    }

private:
    double next()
    {
        std::uint64_t x = state_;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        state_ = x;
        return static_cast<double>((x * 0x2545F4914F6CDD1DULL) >> 11) /
               static_cast<double>(1ULL << 53);
    }

    std::uint64_t state_;
    double lo_, hi_;
    bool int_;
};

// --------------------------------------------------------------------------- deriv / integ

/// Derivative or integral of a number stream over logical time (per second).
class Calculus final : public Node
{
public:
    explicit Calculus(bool integrate)
        : integrate_(integrate)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (is_msg(value, "reset") || is_msg(value, "clear")) {
            last_.reset();
            sum_ = 0.0;
            return;
        }
        const auto x = value.as_f64();
        if (!x) {
            ctx.error("expected a number, got " + quoted(value));
            return;
        }
        const Time now = ctx.now();
        double out;
        if (!last_) {
            out = integrate_ ? sum_ : 0.0;
        } else {
            const double dt = secs(now) - secs(last_->first);
            if (integrate_) {
                sum_ += (*x + last_->second) / 2.0 * dt;
                out = sum_;
            } else {
                out = dt > 0.0 ? (*x - last_->second) / dt : 0.0;
            }
        }
        last_ = std::pair{now, *x};
        ctx.emit(0, Value::from(out));
    }

private:
    bool integrate_;
    std::optional<std::pair<Time, double>> last_;
    double sum_ = 0.0;
};

std::uint64_t clock_seed()
{
    const std::int64_t ns = Timestamp::now().ns_since_epoch;
    return (ns < 0 ? 0 - static_cast<std::uint64_t>(ns) : static_cast<std::uint64_t>(ns)) | 1;
}

} // namespace

void register_dsp(Registry &r)
{
    const auto doc = [](std::string_view n, std::string_view d, std::string_view a) {
        return NodeDoc(n, "math", d).with_args(a);
    };
    using Created = std::expected<Instance, std::string>;

    r.add(doc("scale",
              "Maps [in-lo, in-hi] to [out-lo, out-hi] linearly; numbers or arrays. @clip limits "
              "to the "
              "output range.",
              "<in-lo> <in-hi> <out-lo> <out-hi> [@clip]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const auto it = attrs.find("clip");
              const double clip = it != attrs.end() && it->second.is_truthy() ? 1.0 : 0.0;
              std::vector<double> params;
              for (const auto &[i, d] : {std::pair{0, 0.0}, {1, 1.0}, {2, 0.0}, {3, 1.0}}) {
                  const auto x = num(args, static_cast<std::size_t>(i), d);
                  if (!x)
                      return std::unexpected(x.error());
                  params.push_back(*x);
              }
              params.push_back(clip);
              Ports p = Ports().hot("in", PortType::Any, "number or array");
              for (const char *n : {"in-lo", "in-hi", "out-lo", "out-hi"})
                  p = p.cold(n, PortType::Number, port_help(n));
              return Instance::make<Mapper>(p.outlet("out", PortType::Any, "the result"),
                                            std::move(params), &scale);
          });
    r.add(doc("clip", "Limits numbers (or arrays) to [lo, hi].", "<lo> <hi>"),
          [](std::span<const Value> args, const Attrs &) -> Created {
              const auto lo = num(args, 0, 0.0);
              if (!lo)
                  return std::unexpected(lo.error());
              const auto hi = num(args, 1, 1.0);
              if (!hi)
                  return std::unexpected(hi.error());
              return Instance::make<Mapper>(Ports()
                                                .hot("in", PortType::Any, "number or array")
                                                .cold("lo", PortType::Number, "lower limit")
                                                .cold("hi", PortType::Number, "upper limit")
                                                .outlet("out", PortType::Any, "the result"),
                                            std::vector<double>{*lo, *hi}, &clip_fn);
          });
    struct StatDef
    {
        const char *name;
        Stat stat;
        const char *desc;
    };
    for (const StatDef d :
         {StatDef{"mean", Stat::Mean, "Mean of the last N numbers (sliding window)."},
          StatDef{"rms", Stat::Rms, "RMS of the last N numbers."},
          StatDef{"std", Stat::Std, "Standard deviation of the last N numbers."},
          StatDef{"median", Stat::Median, "Median of the last N numbers (spike filter)."},
          StatDef{"minmax", Stat::MinMax,
                  "Minimum (left) and maximum (right) of the last N numbers."}}) {
        r.add(doc(d.name, d.desc, "[N=10]  (clear empties)"),
              [d](std::span<const Value> args, const Attrs &) -> Created {
                  const auto n = num(args, 0, 10.0);
                  if (!n)
                      return std::unexpected(n.error());
                  Ports p = Ports()
                                .hot("in", PortType::Any, "number, or clear")
                                .cold("N", PortType::Number, "window length");
                  p = d.stat == Stat::MinMax
                          ? p.outlet("min", PortType::Float, "smallest in the window")
                                .outlet("max", PortType::Float, "largest in the window")
                          : p.outlet("out", PortType::Float, "the result");
                  return Instance::make<Window>(std::move(p), d.stat,
                                                static_cast<std::size_t>(std::max<std::int64_t>(
                                                    as_i64(std::fmax(*n, 1.0)), 1)));
              });
    }
    r.add(doc("ema", "Exponential moving average: y += alpha * (x - y). reset forgets.",
              "[alpha=0.1]"),
          [](std::span<const Value> args, const Attrs &) -> Created {
              const auto alpha = num(args, 0, 0.1);
              if (!alpha)
                  return std::unexpected(alpha.error());
              return Instance::make<Ema>(Ports()
                                             .hot("in", PortType::Any, "number or reset")
                                             .cold("alpha", PortType::Number, "0..1")
                                             .outlet("out", PortType::Float, "the result"),
                                         std::clamp(*alpha, 0.0, 1.0));
          });
    r.add(doc("pid",
              "PID controller: left measurement (hot), then setpoint, kp, ki, kd. dt from logical "
              "time; "
              "@min @max limit the output (anti-windup). reset clears.",
              "<kp> [ki] [kd] [@min] [@max]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const auto kp = num(args, 0, 1.0);
              if (!kp)
                  return std::unexpected(kp.error());
              const auto ki = num(args, 1, 0.0);
              if (!ki)
                  return std::unexpected(ki.error());
              const auto kd = num(args, 2, 0.0);
              if (!kd)
                  return std::unexpected(kd.error());
              const auto attr = [&attrs](const char *n) -> std::optional<double> {
                  const auto it = attrs.find(n);
                  return it == attrs.end() ? std::nullopt : it->second.as_f64();
              };
              return Instance::make<Pid>(
                  Ports()
                      .hot("measurement", PortType::Any, "process value, or reset")
                      .cold("setpoint", PortType::Number, "the value to hold")
                      .cold("kp", PortType::Number, "proportional gain")
                      .cold("ki", PortType::Number, "integral gain")
                      .cold("kd", PortType::Number, "derivative gain")
                      .outlet("output", PortType::Float, "what to give the actuator"),
                  *kp, *ki, *kd, attr("min"), attr("max"));
          });
    r.add(doc("line",
              "Ramps to a target: `target time-ms` ramps (output every grain ms), a number jumps, "
              "stop halts.",
              "[initial=0] [grain-ms=20]"),
          [](std::span<const Value> args, const Attrs &) -> Created {
              const auto v = num(args, 0, 0.0);
              if (!v)
                  return std::unexpected(v.error());
              const auto grain = num(args, 1, 20.0);
              if (!grain)
                  return std::unexpected(grain.error());
              return Instance::make<Line>(
                  Ports()
                      .hot("in", PortType::Any, "`target ms`, number, or stop")
                      .cold("grain", PortType::Number, "output interval, ms")
                      .outlet("out", PortType::Float, "the result"),
                  *v, std::max(millis(*grain), nanoseconds(std::chrono::milliseconds(1))));
          });
    r.add(doc("random",
              "Uniform random number in [lo, hi) on any input; @int for integers; `seed N` makes "
              "it repeatable.",
              "[lo=0] [hi=1] [@int]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const auto lo = num(args, 0, 0.0);
              if (!lo)
                  return std::unexpected(lo.error());
              const auto hi = num(args, 1, 1.0);
              if (!hi)
                  return std::unexpected(hi.error());
              const auto it = attrs.find("int");
              return Instance::make<Random>(Ports()
                                                .hot("bang", PortType::Any, "bang, or `seed N`")
                                                .cold("lo", PortType::Number, "lower limit")
                                                .cold("hi", PortType::Number, "upper limit")
                                                .outlet("out", PortType::Number, "the result"),
                                            clock_seed(), *lo, *hi,
                                            it != attrs.end() && it->second.is_truthy())
                  .with_policy(Policy::HotCold);
          });
    struct CalcDef
    {
        const char *name;
        bool integrate;
        const char *desc;
    };
    for (const CalcDef d :
         {CalcDef{"deriv", false,
                  "Derivative of a number stream per second of logical time. reset forgets."},
          CalcDef{"integ", true,
                  "Integral (trapezoid) of a number stream over logical time in seconds. reset "
                  "zeroes."}}) {
        r.add(doc(d.name, d.desc, ""), [d](std::span<const Value>, const Attrs &) -> Created {
            return Instance::make<Calculus>(Ports()
                                                .hot("in", PortType::Any, "number or reset")
                                                .outlet("out", PortType::Float, "the result"),
                                            d.integrate);
        });
    }
}

} // namespace hy::nodes_std
