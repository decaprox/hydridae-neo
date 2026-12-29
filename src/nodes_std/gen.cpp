// Signal generators (owner, 2026-12-04): `gen.sin`, `gen.tri`, `gen.square` (with its duty cycle),
// `gen.phase` (a ramp 0..1) and `gen.waveform` (plays an array or a waveform). Each runs on its
// own clock at @rate samples a second, started and stopped as `metro` is, and sends a number per
// sample, or with @block N a waveform of N samples at a time. With @rate 0 it has no clock: every
// bang on the left sends the value at that moment of logical time.
#include <algorithm>
#include <cmath>
#include <numbers>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "signal.hpp"

namespace hy::nodes_std {
namespace {

using std::chrono::nanoseconds;

enum class Shape { Sin, Tri, Square, Phase, Table };

std::optional<double> attr_num(const Attrs &attrs, const char *name)
{
    const auto it = attrs.find(name);
    return it == attrs.end() ? std::nullopt : it->second.as_f64();
}

/// Start (true), stop (false), or neither.
std::optional<bool> on_off(const Value &v)
{
    if (v == Value::bang())
        return true;
    if (const Symbol *s = v.get_if<Symbol>()) {
        if (s->view() == "start")
            return true;
        if (s->view() == "stop")
            return false;
    }
    if (v.is_number())
        return v.is_truthy();
    return std::nullopt;
}

struct Settings
{
    double freq = 1;   // Hz (not used by the table)
    double rate = 100; // samples a second; 0: a sample per bang
    double amp = 1;
    double offset = 0;
    double phase = 0;  // where it starts, 0..1
    double duty = 0.5; // the square: the part of a period it is high
    std::size_t block = 0;
    bool autostart = false;
    bool loop = true; // the table: again from the start at its end
    bool rate_given = false;
};

class Gen final : public Node
{
public:
    Gen(Shape shape, Settings s)
        : shape_(shape)
        , s_(s)
        , p_(wrap(s.phase))
    {}

    void on_start(Ctx &ctx) override
    {
        if (resume_) // recreated while it ran (a new frequency): it goes on
            resume(ctx, *resume_);
        else if (s_.autostart)
            start(ctx);
        resume_.reset();
    }

    /// What a recreation (a new frequency in the box) must not lose: whether it runs and when it
    /// last sent, the phase, the place in the table and the table itself.
    std::optional<Value> save_state() override
    {
        std::vector<Value> table;
        table.reserve(table_.size());
        for (const double x : table_)
            table.push_back(Value::from(x));
        return Value::list({Value::from(timer_ ? static_cast<std::int64_t>(tick_.ns) : -1),
                            Value::from(p_), Value::from(static_cast<std::int64_t>(k_)),
                            Value::from(have_last_ ? static_cast<std::int64_t>(last_.ns) : -1),
                            Value::list(std::move(table))});
    }
    void load_state(Ctx &, Value state) override
    {
        const auto *l = state.get_if<ListPtr>();
        if (!l || (*l)->size() != 5)
            return;
        const std::vector<Value> &v = **l;
        const auto i64 = [](const Value &x) {
            const auto *i = x.get_if<std::int64_t>();
            return i ? *i : -1;
        };
        if (const auto t = i64(v[0]); t >= 0)
            resume_ = Time{static_cast<std::uint64_t>(t)};
        if (const auto p = v[1].as_f64())
            p_ = wrap(*p);
        if (const auto t = i64(v[3]); t >= 0) {
            last_ = Time{static_cast<std::uint64_t>(t)};
            have_last_ = true;
        }
        if (const auto *t = v[4].get_if<ListPtr>()) {
            table_.clear();
            for (const Value &x : **t)
                table_.push_back(x.as_f64().value_or(0.0));
        }
        k_ = static_cast<std::size_t>(std::max<std::int64_t>(i64(v[2]), 0));
    }

    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (shape_ == Shape::Table) {
                set_table(ctx, value);
            } else if (const auto f = value.as_f64()) {
                s_.freq = *f;
            } else {
                ctx.error("frequency must be a number, got " + quoted(value));
            }
            return;
        }
        if (inlet == 2) { // the square's duty cycle
            if (const auto d = value.as_f64())
                s_.duty = std::clamp(*d, 0.0, 1.0);
            else
                ctx.error("duty must be a number 0..1, got " + quoted(value));
            return;
        }
        if (const Symbol *sym = value.get_if<Symbol>(); sym && sym->view() == "reset") {
            p_ = wrap(s_.phase);
            k_ = 0;
            return;
        }
        if (s_.rate <= 0) { // no clock: a bang sends the value now
            if (value == Value::bang()) {
                advance_to(ctx.now());
                ctx.emit(0, Value::from(sample()));
            } else {
                ctx.error("expected bang or reset, got " + quoted(value));
            }
            return;
        }
        const auto on = on_off(value);
        if (!on)
            ctx.error("expected bang, start, stop, a number or reset, got " + quoted(value));
        else if (*on)
            start(ctx);
        else
            stop(ctx);
    }

    void on_timer(Ctx &ctx, std::uint64_t) override
    {
        emit_block(ctx);
        tick_ = next_;
        next_ = next_ + period();
        while (next_ <= ctx.now()) // fell behind: the missed samples are skipped
            next_ = next_ + period();
        timer_ = ctx.schedule_at(next_, 0);
    }

    bool on_attr(Ctx &ctx, std::string_view name, const Value &v) override
    {
        const auto x = v.as_f64();
        if (name == "rate" && x) {
            s_.rate = std::max(*x, 0.0);
            s_.rate_given = true;
        } else if (name == "amp" && x) {
            s_.amp = *x;
        } else if (name == "offset" && x) {
            s_.offset = *x;
        } else if (name == "phase" && x) {
            s_.phase = *x;
        } else if (name == "duty" && x) {
            s_.duty = std::clamp(*x, 0.0, 1.0);
        } else if (name == "block" && x) {
            s_.block = static_cast<std::size_t>(std::clamp(*x, 0.0, 1e6));
        } else if (name == "autostart") {
            s_.autostart = v.is_truthy();
            if (s_.autostart && !timer_ && s_.rate > 0) // turned on: it starts now, as on load
                start(ctx);
        } else if (name == "loop") {
            s_.loop = v.is_truthy();
        } else {
            return false;
        }
        return true;
    }

private:
    static double wrap(double p) { return p - std::floor(p); }

    nanoseconds period() const
    {
        const double per = static_cast<double>(std::max<std::size_t>(s_.block, 1)) / s_.rate;
        return std::max(millis(per * 1000.0), nanoseconds(std::chrono::microseconds(100)));
    }

    void start(Ctx &ctx)
    {
        stop(ctx);
        last_ = ctx.now();
        emit_block(ctx);
        tick_ = ctx.now();
        next_ = tick_ + period();
        timer_ = ctx.schedule_at(next_, 0);
    }
    /// Goes on from the sample sent at `last`: the next one a period (the new one) after it, or
    /// now if that is already past. Without a clock (@rate 0) there is nothing to go on with.
    void resume(Ctx &ctx, Time last)
    {
        if (s_.rate <= 0)
            return;
        if (last + period() <= ctx.now()) {
            start(ctx);
            return;
        }
        tick_ = last;
        next_ = last + period();
        timer_ = ctx.schedule_at(next_, 0);
    }
    void stop(Ctx &ctx)
    {
        if (timer_) {
            ctx.cancel(*timer_);
            timer_.reset();
        }
    }

    /// The phase moves on by the time since the last value (a clockless generator).
    void advance_to(Time t)
    {
        if (have_last_) {
            const double dt = static_cast<double>((t - last_).count()) / 1e9;
            p_ = wrap(p_ + s_.freq * dt);
        }
        last_ = t;
        have_last_ = true;
    }

    /// The value now, then a step of one sample.
    double sample()
    {
        double y = 0;
        switch (shape_) {
        case Shape::Sin:
            y = std::sin(2 * std::numbers::pi * p_);
            break;
        case Shape::Tri: // starts at 0 rising, as the sine
            y = p_ < 0.25 ? 4 * p_ : p_ < 0.75 ? 2 - 4 * p_ : 4 * p_ - 4;
            break;
        case Shape::Square:
            y = p_ < s_.duty ? 1 : -1;
            break;
        case Shape::Phase:
            y = p_;
            break;
        case Shape::Table:
            if (table_.empty()) {
                y = 0;
            } else {
                if (k_ >= table_.size())
                    k_ = s_.loop ? 0 : table_.size() - 1;
                y = table_[k_];
                if (k_ + 1 < table_.size() || s_.loop)
                    ++k_;
            }
            return s_.offset + s_.amp * y;
        }
        if (s_.rate > 0)
            p_ = wrap(p_ + s_.freq / s_.rate);
        return s_.offset + s_.amp * y;
    }

    void emit_block(Ctx &ctx)
    {
        if (shape_ == Shape::Table && table_.empty())
            return; // nothing to play yet
        if (s_.block == 0) {
            ctx.emit(0, Value::from(sample()));
            return;
        }
        std::vector<double> xs(s_.block);
        for (double &x : xs)
            x = sample();
        ctx.emit(0, to_value(std::move(xs), Meta{ctx.wall_time(), 1.0 / s_.rate, std::nullopt}));
    }

    void set_table(Ctx &ctx, const Value &v)
    {
        auto data = samples(v);
        if (!data) {
            ctx.error("expected an array, a waveform or a list of numbers, got " +
                      std::string(v.type_name()));
            return;
        }
        table_ = std::move(data->first);
        k_ = 0;
        // a waveform plays at its own rate unless @rate says otherwise
        if (data->second && data->second->dt > 0 && !s_.rate_given)
            s_.rate = 1.0 / data->second->dt;
        ctx.clear_error();
    }

    Shape shape_;
    Settings s_;
    double p_;
    std::vector<double> table_;
    std::size_t k_ = 0;
    Time next_, last_, tick_;
    bool have_last_ = false;
    std::optional<TimerId> timer_;
    std::optional<Time> resume_;
};

Settings settings_of(std::span<const Value> args, const Attrs &attrs)
{
    Settings s;
    if (!args.empty())
        if (const auto f = args[0].as_f64())
            s.freq = *f;
    if (const auto x = attr_num(attrs, "rate")) {
        s.rate = std::max(*x, 0.0);
        s.rate_given = true;
    }
    s.amp = attr_num(attrs, "amp").value_or(1.0);
    s.offset = attr_num(attrs, "offset").value_or(0.0);
    s.phase = attr_num(attrs, "phase").value_or(0.0);
    s.duty = std::clamp(attr_num(attrs, "duty").value_or(0.5), 0.0, 1.0);
    s.block =
        static_cast<std::size_t>(std::clamp(attr_num(attrs, "block").value_or(0.0), 0.0, 1e6));
    if (const auto it = attrs.find("autostart"); it != attrs.end())
        s.autostart = it->second.is_truthy();
    if (const auto it = attrs.find("loop"); it != attrs.end())
        s.loop = it->second.is_truthy();
    return s;
}

} // namespace

void register_gen(Registry &r)
{
    using Created = std::expected<Instance, std::string>;
    const std::string common =
        " Left: bang/start/non-zero starts, 0/stop stops, reset goes back to @phase. @rate "
        "samples a second (100; 0: no clock, a bang sends the value at that moment) @amp (1) "
        "@offset (0) @phase 0..1 @block N (a waveform of N samples at a time) @autostart";
    struct Def
    {
        const char *name;
        Shape shape;
        const char *what;
    };
    for (const Def &d :
         {Def{"gen.sin", Shape::Sin, "Sine wave."}, Def{"gen.tri", Shape::Tri, "Triangle wave."},
          Def{"gen.square", Shape::Square,
              "Square wave, @duty 0..1 of the period high (0.5); right: duty."},
          Def{"gen.phase", Shape::Phase, "Phase ramp 0..1 (a sawtooth)."}}) {
        const std::string syntax =
            std::string("[freq=1]") + (d.shape == Shape::Square ? " [@duty 0.5]" : "") +
            " [@rate 100] [@amp 1] [@offset 0] [@phase 0] [@block 0] [@autostart]";
        r.add(NodeDoc(d.name, "gen", std::string(d.what) + common).with_args(syntax),
              [shape = d.shape](std::span<const Value> args, const Attrs &attrs) -> Created {
                  if (!args.empty() && !args[0].is_number())
                      return std::unexpected("frequency must be a number, got " + quoted(args[0]));
                  Ports p = Ports()
                                .hot("on/off", PortType::Any, "bang, start, stop, 0/1, reset")
                                .cold("freq", PortType::Number, "frequency, Hz");
                  if (shape == Shape::Square)
                      p = p.cold("duty", PortType::Number, "the part of a period high, 0..1");
                  const Settings s = settings_of(args, attrs);
                  p = p.outlet("out", s.block > 0 ? PortType::Waveform : PortType::Float,
                               "the wave: a number, or a waveform with @block");
                  return Instance::make<Gen>(std::move(p), shape, s);
              });
    }
    r.add(NodeDoc("gen.waveform", "gen",
                  "Plays an array, a waveform or a list of numbers sample by sample (right inlet), "
                  "at the waveform's own rate (1/dt) unless @rate is given; @loop (1) starts it "
                  "again at the end, else it holds the last sample." +
                      common)
              .with_args("[@rate 100] [@loop 1] [@amp 1] [@offset 0] [@block 0] [@autostart]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const Settings s = settings_of(args, attrs);
              Ports p = Ports()
                            .hot("on/off", PortType::Any, "bang, start, stop, 0/1, reset")
                            .cold("data", PortType::Any, "array, waveform or list of numbers")
                            .outlet("out", s.block > 0 ? PortType::Waveform : PortType::Float,
                                    "the wave: a number, or a waveform with @block");
              return Instance::make<Gen>(std::move(p), Shape::Table, s);
          });
}

} // namespace hy::nodes_std
