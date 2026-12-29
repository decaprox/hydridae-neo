#include <algorithm>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

using std::chrono::nanoseconds;

/// Smallest allowed period, so that a zero interval cannot stall the scheduler.
constexpr nanoseconds min_period = std::chrono::microseconds(100);

std::expected<double, std::string> ms_arg(std::span<const Value> args, std::string_view name,
                                          std::optional<double> fallback)
{
    if (!args.empty()) {
        if (const auto v = args[0].as_f64())
            return *v;
        return std::unexpected(std::string(name) + " must be a number, got " + quoted(args[0]));
    }
    if (fallback)
        return *fallback;
    return std::unexpected(std::string(name) + " expected");
}

/// A control input: true = start, false = stop, nullopt = not a control.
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

class Metro final : public Node
{
public:
    Metro(nanoseconds period, bool autostart)
        : period_(period)
        , autostart_(autostart)
    {}

    void on_start(Ctx &ctx) override
    {
        if (resume_) // recreated while it ran (a new interval): it goes on
            resume(ctx, *resume_);
        else if (autostart_)
            start(ctx);
        resume_.reset();
    }

    /// Whether it runs and when it last ticked, so that a recreation (a new interval in the box)
    /// does not stop it.
    std::optional<Value> save_state() override
    {
        if (!timer_)
            return std::nullopt;
        return Value::from(static_cast<std::int64_t>(tick_.ns));
    }
    void load_state(Ctx &, Value state) override
    {
        if (const auto *t = state.get_if<std::int64_t>(); t && *t >= 0)
            resume_ = Time{static_cast<std::uint64_t>(*t)};
    }

    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (const auto ms = value.as_f64())
                period_ = std::max(millis(*ms), min_period);
            else
                ctx.error("interval must be a number, got " + quoted(value));
            return;
        }
        const auto on = on_off(value);
        if (!on)
            ctx.error("expected bang, start, stop or a number, got " + quoted(value));
        else if (*on)
            start(ctx);
        else
            stop(ctx);
    }

    void on_timer(Ctx &ctx, std::uint64_t) override
    {
        ctx.emit(0, Value::bang());
        tick_ = next_;
        // The next tick is relative to the previous *logical* tick: no drift. If we fell behind by
        // more than a period, the missed ticks are skipped.
        next_ = next_ + period_;
        while (next_ <= ctx.now())
            next_ = next_ + period_;
        timer_ = ctx.schedule_at(next_, 0);
    }

    bool on_attr(Ctx &ctx, std::string_view name, const Value &value) override
    {
        if (name == "autostart") {
            autostart_ = value.is_truthy();
            if (autostart_ && !timer_) // turned on: it starts now, as it would on load
                start(ctx);
            return true;
        }
        return false;
    }

private:
    void start(Ctx &ctx)
    {
        stop(ctx);
        ctx.emit(0, Value::bang());
        tick_ = ctx.now();
        next_ = tick_ + period_;
        timer_ = ctx.schedule_at(next_, 0);
    }
    /// Goes on from the tick at `last`: the next one a period (the new one) after it, or now if
    /// that is already past.
    void resume(Ctx &ctx, Time last)
    {
        if (last + period_ <= ctx.now()) {
            start(ctx);
            return;
        }
        tick_ = last;
        next_ = last + period_;
        timer_ = ctx.schedule_at(next_, 0);
    }
    void stop(Ctx &ctx)
    {
        if (timer_) {
            ctx.cancel(*timer_);
            timer_.reset();
        }
    }

    nanoseconds period_;
    bool autostart_;
    Time next_, tick_;
    std::optional<TimerId> timer_;
    std::optional<Time> resume_;
};

class Delay final : public Node
{
public:
    explicit Delay(nanoseconds time)
        : time_(time)
    {}

    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (const auto ms = value.as_f64())
                time_ = millis(*ms);
            else
                ctx.error("delay time must be a number, got " + quoted(value));
            return;
        }
        if (value == Value::bang()) {
            restart(ctx);
        } else if (const Symbol *s = value.get_if<Symbol>(); s && s->view() == "stop") {
            cancel(ctx);
        } else if (value.is_number()) {
            time_ = millis(value.as_f64().value_or(0.0));
            restart(ctx);
        } else {
            ctx.error("expected bang, stop or a delay time, got " + quoted(value));
        }
    }

    void on_timer(Ctx &ctx, std::uint64_t) override
    {
        timer_.reset();
        ctx.emit(0, Value::bang());
    }

private:
    void cancel(Ctx &ctx)
    {
        if (timer_) {
            ctx.cancel(*timer_);
            timer_.reset();
        }
    }
    void restart(Ctx &ctx)
    {
        cancel(ctx);
        timer_ = ctx.schedule_in(time_, 0);
    }

    nanoseconds time_;
    std::optional<TimerId> timer_;
};

} // namespace

void register_time(Registry &r)
{
    r.add(NodeDoc("metro", "time",
                  "Sends bangs periodically. Left: bang/start/non-zero starts, 0/stop stops. "
                  "Ticks follow logical time and do not drift.")
              .with_args("<interval-ms> [@autostart]"),
          [](std::span<const Value> args,
             const Attrs &attrs) -> std::expected<Instance, std::string> {
              const auto ms = ms_arg(args, "interval", 1000.0);
              if (!ms)
                  return std::unexpected(ms.error());
              const auto autostart = attrs.find("autostart");
              return Instance::make<Metro>(
                  Ports()
                      .hot("on/off", PortType::Any, "bang, start, stop, 0/1")
                      .cold("interval", PortType::Number, "interval, ms")
                      .outlet("tick", PortType::Bang, "bang every interval"),
                  std::max(millis(*ms), min_period),
                  autostart != attrs.end() && autostart->second.is_truthy());
          });
    r.add(
        NodeDoc("delay", "time",
                "Delays a bang. A new bang restarts the delay; a number sets the time and starts; "
                "stop cancels.")
            .alias("del")
            .with_args("<time-ms>"),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            const auto ms = ms_arg(args, "delay time", 0.0);
            if (!ms)
                return std::unexpected(ms.error());
            return Instance::make<Delay>(Ports()
                                             .hot("in", PortType::Any, "bang, stop, or time in ms")
                                             .cold("time", PortType::Number, "delay time, ms")
                                             .outlet("bang", PortType::Bang, "the bang, later"),
                                         millis(*ms));
        });
}

} // namespace hy::nodes_std
