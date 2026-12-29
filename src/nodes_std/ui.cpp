// UI nodes: the state lives in the engine, clients only draw it (ADR-0001; 05-nodes §5;
// rust:crates/hy-nodes-std/src/ui.rs).
//
// Inputs: button, toggle, number, slider, knob, textedit, menu, radio. Indicators: display, led,
// gauge, bar. Charts: chart (strip chart), plot, xy, histogram, table, textlog; logic.
// Presentation attributes (`@size w h`, `@label`, `@unit`, `@decimals`, `@color`) are read by
// clients; range attributes (`@min`, `@max`, `@int`) also by the node.
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <tuple>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

using Created = std::expected<Instance, std::string>;

/// Attributes that only clients care about; nodes accept them in place.
bool is_presentation(std::string_view name)
{
    for (const char *n : {"size", "label", "unit", "decimals", "color", "orient", "persist"})
        if (name == n)
            return true;
    return false;
}

std::optional<double> attr_f64(const Attrs &attrs, const char *name)
{
    const auto it = attrs.find(name);
    return it == attrs.end() ? std::nullopt : it->second.as_f64();
}

bool is_clear(const Value &v)
{
    const auto *s = v.get_if<Symbol>();
    return s && s->view() == "clear";
}

std::int64_t as_i64(double x)
{
    return Value::from(x).to_i64_lossy();
}

std::size_t to_usize(std::int64_t n)
{
    return static_cast<std::size_t>(std::max<std::int64_t>(n, 0));
}

std::string text_of_value(const Value &v)
{
    if (const auto *s = v.get_if<StringPtr>())
        return std::string(**s);
    return to_string(v);
}

// ------------------------------------------------------------------ button / toggle

class Button final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value) override { press(ctx); }
    void on_ui(Ctx &ctx, Value) override { press(ctx); }
    std::optional<Value> ui_state() override { return Value::from(presses_); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    void press(Ctx &ctx)
    {
        ++presses_;
        ctx.ui_changed();
        ctx.emit(0, Value::bang());
    }
    std::int64_t presses_ = 0;
};

/// A Max-style message box (an editor-only addition, no Rust counterpart): a click, or any input,
/// sends its contents: one argument as it is (`bang` is a bang), several as a list.
class Message final : public Node
{
public:
    explicit Message(std::span<const Value> args)
    {
        const auto *sym = args.size() == 1 ? args[0].get_if<Symbol>() : nullptr;
        if (sym && sym->view() == "bang")
            content_ = Value::bang();
        else if (args.size() == 1)
            content_ = args[0];
        else if (!args.empty())
            content_ = Value::list(std::vector<Value>(args.begin(), args.end()));
        else
            content_ = Value::bang();
    }
    void on_input(Ctx &ctx, std::size_t, Value) override { send(ctx); }
    void on_ui(Ctx &ctx, Value) override { send(ctx); }
    std::optional<Value> ui_state() override { return Value::from(presses_); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    void send(Ctx &ctx)
    {
        ++presses_;
        ctx.ui_changed();
        ctx.emit(0, content_);
    }
    Value content_;
    std::int64_t presses_ = 0;
};

/// An oscilloscope: every inlet is a channel; numbers are appended to a ring of `@samples`
/// samples, an array replaces the channel. The client draws it with a trigger (`@trigger`).
class Scope final : public Node
{
public:
    Scope(std::size_t channels, std::size_t samples)
        : chans_(channels)
        , samples_(samples)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet >= chans_.size())
            return;
        if (is_clear(value)) {
            for (auto &c : chans_)
                c.clear();
        } else if (const auto *a = value.get_if<Array>()) {
            auto &c = chans_[inlet];
            c.clear();
            for (std::size_t i = 0; i < a->size(); ++i)
                if (const auto x = a->get_f64(i))
                    c.push_back(*x);
            trim(c);
        } else if (const auto v = value.as_f64()) {
            chans_[inlet].push_back(*v);
            trim(chans_[inlet]);
        } else {
            ctx.error("expected a number, an array or clear, got " +
                      std::string(value.type_name()));
            return;
        }
        ctx.clear_error();
        ctx.ui_changed();
    }
    std::optional<Value> ui_state() override
    {
        std::vector<Value> out;
        for (const auto &c : chans_)
            out.push_back(Value::array(Array::f64(std::vector<double>(c.begin(), c.end()))));
        return Value::list(std::move(out));
    }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &value) override
    {
        if (name == "samples")
            samples_ = std::clamp<std::size_t>(
                static_cast<std::size_t>(std::max(value.as_f64().value_or(512), 0.0)), 16, 65536);
        ctx.ui_changed();
        return is_presentation(name) || name == "samples" || name == "min" || name == "max" ||
               name == "trigger";
    }

private:
    void trim(std::deque<double> &c) const
    {
        while (c.size() > samples_ * 2) // the client shows `@samples` after its trigger
            c.pop_front();
    }
    std::vector<std::deque<double>> chans_;
    std::size_t samples_;
};

/// A text note in Markdown (an editor-only addition, no Rust counterpart): no ports, nothing runs.
/// The clients draw `@text` (else the arguments) under the other objects, in the colour that
/// `@tone` (`text`, `weak`, `dim`) names; a note can be on the front panel like any widget.
class Note final : public Node
{
public:
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "text" || name == "tone" || is_presentation(name);
    }
};

class Toggle final : public Node
{
public:
    explicit Toggle(bool on)
        : on_(on)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        set(ctx, value == Value::bang() ? !on_ : value.is_truthy());
    }
    void on_ui(Ctx &ctx, Value value) override { set(ctx, value.is_truthy()); }
    std::optional<Value> ui_state() override { return Value::from(on_); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    void set(Ctx &ctx, bool on)
    {
        on_ = on;
        ctx.ui_changed();
        ctx.emit(0, Value::from(on));
    }
    bool on_;
};

/// A gate with a switch (owner, 2026-12-04): messages on the left pass to the outlet only while
/// it is open. A click flips it; the right inlet: bang flips, a number sets (non-zero = open).
class Valve final : public Node
{
public:
    explicit Valve(bool open)
        : open_(open)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 0) {
            if (open_)
                ctx.emit(0, std::move(value));
            return;
        }
        set(ctx, value == Value::bang() ? !open_ : value.is_truthy());
    }
    void on_ui(Ctx &ctx, Value value) override { set(ctx, value.is_truthy()); }
    std::optional<Value> ui_state() override { return Value::from(open_); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    void set(Ctx &ctx, bool open)
    {
        if (open_ == open)
            return;
        open_ = open;
        ctx.ui_changed();
    }
    bool open_;
};

// ------------------------------------------------------------------ number / slider / knob

/// A number with an optional range. Left: a number sets and outputs, bang outputs. Right: sets
/// silently.
class Ranged final : public Node
{
public:
    Ranged(std::span<const Value> args, const Attrs &attrs,
           std::optional<std::pair<double, double>> default_range)
        : min_(attr_f64(attrs, "min"))
        , max_(attr_f64(attrs, "max"))
    {
        if (!min_ && default_range)
            min_ = default_range->first;
        if (!max_ && default_range)
            max_ = default_range->second;
        const auto it = attrs.find("int");
        int_ = it != attrs.end() && it->second.is_truthy();
        double init = 0.0;
        if (const auto a = args.empty() ? std::nullopt : args[0].as_f64())
            init = *a;
        else if (min_)
            init = *min_;
        value_ = clamp(init);
    }

    bool is_int() const { return int_; }

    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        const auto v = value.as_f64();
        if (value == Value::bang() && inlet == 0)
            ctx.emit(0, out());
        else if (v)
            set(ctx, *v, inlet == 0);
        else
            ctx.error("expected a number or bang, got " + quoted(value));
    }
    void on_ui(Ctx &ctx, Value value) override
    {
        if (const auto v = value.as_f64())
            set(ctx, *v, true);
    }
    std::optional<Value> ui_state() override { return out(); }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &value) override
    {
        if (name == "min")
            min_ = value.as_f64();
        else if (name == "max")
            max_ = value.as_f64();
        else if (name == "int")
            int_ = value.is_truthy();
        else
            return is_presentation(name) || name == "step";
        value_ = clamp(value_);
        ctx.ui_changed();
        return true;
    }

private:
    double clamp(double v) const
    {
        if (min_)
            v = std::fmax(v, *min_);
        if (max_)
            v = std::fmin(v, *max_);
        return int_ ? std::round(v) : v;
    }
    Value out() const { return int_ ? Value::from(as_i64(value_)) : Value::from(value_); }
    void set(Ctx &ctx, double v, bool output)
    {
        value_ = clamp(v);
        ctx.ui_changed();
        if (output)
            ctx.emit(0, out());
    }

    double value_ = 0.0;
    std::optional<double> min_, max_;
    bool int_ = false;
};

// ------------------------------------------------------------------ textedit / menu / radio

class TextEdit final : public Node
{
public:
    explicit TextEdit(std::string text)
        : text_(std::move(text))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (value == Value::bang()) {
            ctx.emit(0, Value::string(text_));
            return;
        }
        text_ = text_of_value(value);
        ctx.ui_changed();
    }
    void on_ui(Ctx &ctx, Value value) override
    {
        text_ = text_of_value(value);
        ctx.ui_changed();
        ctx.emit(0, Value::string(text_));
    }
    std::optional<Value> ui_state() override { return Value::string(text_); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    std::string text_;
};

/// Choice among the arguments. Outputs the item (right), then the index (left).
class Choice final : public Node
{
public:
    explicit Choice(std::vector<Value> items)
        : items_(std::move(items))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (value == Value::bang()) {
            select(ctx, index_);
        } else if (const auto i = to_i64(value)) {
            select(ctx, *i);
        } else if (const auto it = std::ranges::find_if(
                       items_, [&](const Value &item) { return loose_eq(item, value); });
                   it != items_.end()) {
            select(ctx, it - items_.begin());
        } else {
            ctx.error("no item " + quoted(value));
        }
    }
    void on_ui(Ctx &ctx, Value value) override
    {
        if (const auto i = to_i64(value))
            select(ctx, *i);
    }
    std::optional<Value> ui_state() override { return Value::from(index_); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    void select(Ctx &ctx, std::int64_t index)
    {
        const auto n = static_cast<std::int64_t>(items_.size());
        if (n == 0)
            return;
        index_ = std::clamp<std::int64_t>(index, 0, n - 1);
        ctx.ui_changed();
        ctx.emit(1, items_[static_cast<std::size_t>(index_)]);
        ctx.emit(0, Value::from(index_));
    }
    std::vector<Value> items_;
    std::int64_t index_ = 0;
};

// ------------------------------------------------------------------ indicators

/// Shows the last input. display, led, gauge, bar and table differ only in drawing.
class Indicator final : public Node
{
public:
    Indicator(Value init, bool numeric)
        : value_(std::move(init))
        , numeric_(numeric)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        const bool bang = value == Value::bang();
        if (numeric_ && !value.as_f64() && !bang) {
            ctx.error("expected a number, got " + quoted(value));
            return;
        }
        if (!bang) {
            value_ = std::move(value);
            ctx.clear_error();
            ctx.ui_changed();
        }
    }
    std::optional<Value> ui_state() override { return value_; }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &) override
    {
        ctx.ui_changed();
        return is_presentation(name) || name == "min" || name == "max";
    }

private:
    Value value_;
    bool numeric_;
};

// ------------------------------------------------------------------ chart

/// Maximum points per series sent to clients; more are reduced to min/max per bucket.
constexpr std::size_t kMaxSendPoints = 1000;
constexpr std::size_t kMaxKeepPoints = 20'000;
/// With `@keep all`: every value, up to this many per series (then the oldest go).
constexpr std::size_t kMaxAllPoints = 2'000'000;

using Point = std::pair<double, double>;
using XY = std::pair<std::vector<double>, std::vector<double>>;

/// Reduces `(t, v)` to at most ~kMaxSendPoints keeping the minimum and maximum of each bucket.
XY decimate(const std::deque<Point> &points)
{
    XY out;
    const std::size_t n = points.size();
    if (n <= kMaxSendPoints) {
        for (const auto &[t, v] : points) {
            out.first.push_back(t);
            out.second.push_back(v);
        }
        return out;
    }
    const std::size_t buckets = kMaxSendPoints / 2;
    const std::size_t size = (n + buckets - 1) / buckets;
    const std::vector<Point> all(points.begin(), points.end());
    for (std::size_t from = 0; from < n; from += size) {
        const std::size_t to = std::min(from + size, n);
        Point lo{std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
        Point hi{std::numeric_limits<double>::quiet_NaN(),
                 -std::numeric_limits<double>::infinity()};
        for (std::size_t i = from; i < to; ++i) {
            if (all[i].second < lo.second)
                lo = all[i];
            if (all[i].second > hi.second)
                hi = all[i];
        }
        const auto [first, second] = lo.first <= hi.first ? std::pair(lo, hi) : std::pair(hi, lo);
        out.first.push_back(first.first);
        out.second.push_back(first.second);
        out.first.push_back(second.first);
        out.second.push_back(second.second);
    }
    return out;
}

Value xy_value(std::vector<double> xs, std::vector<double> ys)
{
    return Value::list(
        {Value::array(Array::f64(std::move(xs))), Value::array(Array::f64(std::move(ys)))});
}

/// Strip chart: every input appends `(time, value)` to its inlet's series; keeps `@span` seconds.
/// `@keep all` (else `span`, the scrolling window).
bool keeps_all(const Value &v)
{
    const auto *s = v.get_if<Symbol>();
    return s && s->view() == "all";
}

class Chart final : public Node
{
public:
    Chart(std::size_t n, double span, bool keep_all)
        : series_(n)
        , total_(n)
        , sent_(n)
        , span_(span)
        , all_(keep_all)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (is_clear(value)) {
            for (auto &s : series_)
                s.clear();
            reset_ = true;
            ctx.ui_changed();
            return;
        }
        if (const auto what = dump_of(value)) { // the points kept, out of the outlet
            dump(ctx, *what);
            return;
        }
        const auto v = value.as_f64();
        if (!v) {
            ctx.error("expected a number, clear or dump, got " + quoted(value));
            return;
        }
        const double t = ctx.now().as_millis_f64() / 1000.0;
        if (inlet >= series_.size())
            return;
        series_[inlet].emplace_back(t, *v);
        ++total_[inlet];
        // `@keep span` (the default) scrolls: the last @span seconds; `@keep all` keeps everything
        const double keep_from = all_ ? -std::numeric_limits<double>::infinity() : t - span_ * 1.2;
        keep_from_ = keep_from;
        const std::size_t most = all_ ? kMaxAllPoints : kMaxKeepPoints;
        for (auto &s : series_)
            while (!s.empty() && (s.front().first < keep_from || s.size() > most))
                s.pop_front();
        ctx.ui_changed();
    }
    std::optional<Value> ui_state() override
    {
        std::vector<Value> out;
        for (const auto &s : series_) {
            auto [t, v] = decimate(s);
            out.push_back(xy_value(std::move(t), std::move(v)));
        }
        return Value::list(std::move(out));
    }
    /// X-41: the points since the last frame; the whole thinned state after a `clear`, a change
    /// of @span or @keep, and once a client would hold too many points (it keeps the appended
    /// ones as they are).
    std::optional<SeriesFrame> ui_series() override
    {
        SeriesFrame f;
        f.keep_from = all_ ? -std::numeric_limits<double>::infinity() : keep_from_;
        std::size_t fresh = 0;
        for (std::size_t i = 0; i < series_.size(); ++i)
            fresh += static_cast<std::size_t>(
                std::min<std::uint64_t>(total_[i] - sent_[i], series_[i].size()));
        f.reset = reset_ || fresh > kMaxSendPoints || since_reset_ + fresh > kResetAfterPoints;
        for (std::size_t i = 0; i < series_.size(); ++i) {
            SeriesFrame::Points p;
            if (f.reset) {
                std::tie(p.x, p.y) = decimate(series_[i]);
            } else {
                const auto n = static_cast<std::size_t>(
                    std::min<std::uint64_t>(total_[i] - sent_[i], series_[i].size()));
                for (auto it = series_[i].end() - static_cast<std::ptrdiff_t>(n);
                     it != series_[i].end(); ++it) {
                    p.x.push_back(it->first);
                    p.y.push_back(it->second);
                }
            }
            f.series.push_back(std::move(p));
        }
        since_reset_ = f.reset ? 0 : since_reset_ + fresh;
        reset_ = false;
        sent_ = total_;
        return f;
    }
    std::optional<Value> export_data() override // every point kept, not thinned (X-37)
    {
        std::vector<Value> out;
        for (const auto &s : series_) {
            std::vector<double> t, v;
            for (const auto &[a, b] : s) {
                t.push_back(a);
                v.push_back(b);
            }
            out.push_back(xy_value(std::move(t), std::move(v)));
        }
        return Value::list(std::move(out));
    }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &value) override
    {
        if (name == "span")
            span_ = std::fmax(value.as_f64().value_or(10.0), 0.001);
        if (name == "keep")
            all_ = keeps_all(value);
        reset_ = true;
        ctx.ui_changed();
        return is_presentation(name) || name == "span" || name == "min" || name == "max" ||
               name == "keep";
    }

private:
    enum class Dump { Both, Values, Times };
    /// `dump`, `dump values`, `dump times`; nullopt: not a dump.
    static std::optional<Dump> dump_of(const Value &value)
    {
        std::vector<Value> xs;
        if (const ListPtr *l = value.get_if<ListPtr>(); l && *l)
            xs = **l;
        else
            xs = {value};
        const auto word = [&](std::size_t i) {
            const auto *sym = i < xs.size() ? xs[i].get_if<Symbol>() : nullptr;
            return sym ? sym->view() : std::string_view{};
        };
        if (word(0) != "dump" || xs.size() > 2)
            return std::nullopt;
        if (xs.size() == 1)
            return Dump::Both;
        if (word(1) == "values" || word(1) == "v")
            return Dump::Values;
        if (word(1) == "times" || word(1) == "t")
            return Dump::Times;
        return std::nullopt;
    }
    /// One series: its arrays (`[times values]`, or the one asked for); several: a list of them.
    void dump(Ctx &ctx, Dump what)
    {
        std::vector<Value> out;
        for (const auto &s : series_) {
            std::vector<double> t, v;
            for (const auto &[a, b] : s) {
                t.push_back(a);
                v.push_back(b);
            }
            if (what == Dump::Values)
                out.push_back(Value::array(Array::f64(std::move(v))));
            else if (what == Dump::Times)
                out.push_back(Value::array(Array::f64(std::move(t))));
            else
                out.push_back(xy_value(std::move(t), std::move(v)));
        }
        ctx.emit(0, out.size() == 1 ? std::move(out[0]) : Value::list(std::move(out)));
    }

    /// X-41: after this many points appended to what a client holds, a thinned state again.
    static constexpr std::size_t kResetAfterPoints = 3 * kMaxSendPoints;

    std::vector<std::deque<Point>> series_;
    std::vector<std::uint64_t> total_; // points ever added, per series
    std::vector<std::uint64_t> sent_;  // total_ at the last ui_series
    std::size_t since_reset_ = 0;
    bool reset_ = true;
    double keep_from_ = -std::numeric_limits<double>::infinity();
    double span_;
    bool all_;
};

/// Converts arrays, waveforms and numeric lists to `(x, y)`.
std::optional<XY> to_xy(const Value &value)
{
    const auto index = [](std::size_t n) {
        std::vector<double> xs(n);
        for (std::size_t i = 0; i < n; ++i)
            xs[i] = static_cast<double>(i);
        return xs;
    };
    const auto of_array = [](const Array &a) {
        std::vector<double> ys;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (const auto x = a.get_f64(i))
                ys.push_back(*x);
        return ys;
    };
    if (const auto *a = value.get_if<Array>()) {
        auto ys = of_array(*a);
        return XY{index(ys.size()), std::move(ys)};
    }
    if (const auto *w = value.get_if<WaveformPtr>()) {
        auto ys = of_array((*w)->samples);
        std::vector<double> xs(ys.size());
        for (std::size_t i = 0; i < xs.size(); ++i)
            xs[i] = static_cast<double>(i) * (*w)->dt;
        return XY{std::move(xs), std::move(ys)};
    }
    if (const auto *l = value.get_if<ListPtr>()) {
        std::vector<double> ys;
        for (const Value &v : **l) {
            const auto x = v.as_f64();
            if (!x)
                return std::nullopt;
            ys.push_back(*x);
        }
        return XY{index(ys.size()), std::move(ys)};
    }
    return std::nullopt;
}

/// Plots a whole array / waveform / numeric list.
class Plot final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (auto xy = to_xy(value)) {
            xy_ = std::move(*xy);
            ctx.clear_error();
            ctx.ui_changed();
        } else {
            ctx.error("expected an array, waveform or list of numbers, got " +
                      std::string(value.type_name()));
        }
    }
    std::optional<Value> ui_state() override { return xy_value(xy_.first, xy_.second); }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &) override
    {
        ctx.ui_changed();
        return is_presentation(name) || name == "min" || name == "max";
    }

private:
    XY xy_;
};

/// XY trail: `x y` lists append points; `clear` empties.
class Xy final : public Node
{
public:
    explicit Xy(std::size_t max_points)
        : max_points_(max_points)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (is_clear(value)) {
            points_.clear();
        } else if (const auto *l = value.get_if<ListPtr>(); l && (*l)->size() == 2) {
            const auto x = (**l)[0].as_f64();
            const auto y = (**l)[1].as_f64();
            if (!x || !y) {
                ctx.error("expected `x y`, got " + quoted(value));
                return;
            }
            points_.emplace_back(*x, *y);
            while (points_.size() > max_points_)
                points_.pop_front();
        } else {
            ctx.error("expected `x y` or clear, got " + quoted(value));
            return;
        }
        ctx.ui_changed();
    }
    std::optional<Value> ui_state() override
    {
        std::vector<double> x, y;
        for (const auto &[a, b] : points_) {
            x.push_back(a);
            y.push_back(b);
        }
        return xy_value(std::move(x), std::move(y));
    }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &value) override
    {
        if (name == "points")
            max_points_ = to_i64(value) ? to_usize(std::max<std::int64_t>(*to_i64(value), 1))
                                        : std::size_t{1000};
        ctx.ui_changed();
        return is_presentation(name) || name == "points";
    }

private:
    std::deque<Point> points_;
    std::size_t max_points_;
};

/// Histogram of incoming numbers (kept up to `@window` samples) or of a whole array.
class Histogram final : public Node
{
public:
    Histogram(std::size_t window, std::size_t bins, std::optional<double> min,
              std::optional<double> max)
        : window_(window)
        , bins_(bins)
        , min_(min)
        , max_(max)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (is_clear(value)) {
            samples_.clear();
        } else if (const auto v = value.as_f64()) {
            samples_.push_back(*v);
            while (samples_.size() > window_)
                samples_.pop_front();
        } else if (auto xy = to_xy(value)) {
            samples_.assign(xy->second.begin(), xy->second.end());
        } else {
            ctx.error("expected numbers or an array, got " + std::string(value.type_name()));
            return;
        }
        ctx.ui_changed();
    }
    std::optional<Value> ui_state() override
    {
        double lo = std::numeric_limits<double>::infinity();
        double hi = -std::numeric_limits<double>::infinity();
        for (const double s : samples_) {
            lo = std::fmin(lo, s);
            hi = std::fmax(hi, s);
        }
        if (min_)
            lo = *min_;
        if (max_)
            hi = *max_;
        std::vector<double> counts(bins_, 0.0);
        if (std::isfinite(lo) && std::isfinite(hi)) {
            const double width = std::fmax(hi - lo, std::numeric_limits<double>::epsilon());
            for (const double s : samples_) {
                const double f =
                    std::fmax(std::floor(((s - lo) / width) * static_cast<double>(bins_)), 0.0);
                const std::size_t i = f >= 1e19 ? bins_ - 1 : static_cast<std::size_t>(f);
                if (s >= lo && s <= hi)
                    counts[std::min(i, bins_ - 1)] += 1.0;
            }
        }
        return Value::list({Value::from(lo), Value::from(hi), Value::array(Array::f64(counts))});
    }
    bool on_attr(Ctx &ctx, std::string_view name, const Value &value) override
    {
        if (name == "bins")
            bins_ = to_i64(value) ? to_usize(std::clamp<std::int64_t>(*to_i64(value), 1, 1000))
                                  : std::size_t{20};
        else if (name == "min")
            min_ = value.as_f64();
        else if (name == "max")
            max_ = value.as_f64();
        else if (name == "window")
            window_ = to_i64(value) ? to_usize(std::max<std::int64_t>(*to_i64(value), 1))
                                    : std::size_t{10'000};
        else
            return is_presentation(name);
        ctx.ui_changed();
        return true;
    }

private:
    std::deque<double> samples_;
    std::size_t window_, bins_;
    std::optional<double> min_, max_;
};

/// Keeps the last `@lines` inputs as text.
class TextLog final : public Node
{
public:
    explicit TextLog(std::size_t max)
        : max_(max)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (is_clear(value)) {
            lines_.clear();
        } else {
            lines_.push_back(to_string(value));
            while (lines_.size() > max_)
                lines_.pop_front();
        }
        ctx.ui_changed();
    }
    std::optional<Value> ui_state() override
    {
        std::vector<Value> out;
        for (const auto &l : lines_)
            out.push_back(Value::string(l));
        return Value::list(std::move(out));
    }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    std::deque<std::string> lines_;
    std::size_t max_;
};

// ------------------------------------------------------------------ logic

/// Columns per channel sent to clients for a `Digital` capture.
constexpr std::size_t kLogicBins = 1500;
constexpr std::size_t kLogicMaxAnnotations = 1000;

/// Summary of a capture: per channel and column 0 = low, 1 = high, 2 = toggling.
Value logic_summary(const Digital &d)
{
    const std::size_t n = d.sample_count();
    const std::size_t bins = std::min(n, kLogicBins);
    std::vector<Value> rows;
    for (std::size_t c = 0; c < d.channels.size(); ++c) {
        std::vector<std::uint8_t> col;
        for (std::size_t b = 0; b < bins; ++b) {
            const std::size_t from = b * n / bins;
            const std::size_t to = std::max((b + 1) * n / bins, from + 1);
            const bool first = d.bit(from, c);
            bool toggles = false;
            for (std::size_t i = from; i < std::min(to, n) && !toggles; ++i)
                toggles = d.bit(i, c) != first;
            col.push_back(toggles ? 2 : first ? 1 : 0);
        }
        rows.push_back(Value::array(Array::u8(std::move(col))));
    }
    const auto frac = [n](std::uint64_t s) {
        return n == 0 ? 0.0 : static_cast<double>(s) / static_cast<double>(n);
    };
    std::vector<Value> ann;
    if (d.annotations && *d.annotations) {
        for (const Annotation &a : **d.annotations) {
            if (ann.size() >= kLogicMaxAnnotations)
                break;
            ann.push_back(Value::list(
                {Value::from(frac(a.start)), Value::from(frac(a.end)), Value::string(a.text)}));
        }
    }
    std::vector<Value> channels;
    for (const Symbol s : d.channels)
        channels.push_back(Value::from(s));
    std::map<Symbol, Value> m;
    m.emplace(Symbol::intern("n"), Value::from(static_cast<std::int64_t>(n)));
    m.emplace(Symbol::intern("rate"), Value::from(d.samplerate));
    m.emplace(Symbol::intern("channels"), Value::list(std::move(channels)));
    m.emplace(Symbol::intern("rows"), Value::list(std::move(rows)));
    m.emplace(Symbol::intern("ann"), Value::list(std::move(ann)));
    return Value::dict(std::move(m));
}

/// Shows a logic-analyzer capture (`Digital`).
class Logic final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (const auto *d = value.get_if<DigitalPtr>()) {
            capture_ = *d;
            ctx.clear_error();
            ctx.ui_changed();
        } else if (is_clear(value)) {
            capture_.reset();
            ctx.ui_changed();
        } else {
            ctx.error("expected a capture (digital), got " + std::string(value.type_name()));
        }
    }
    std::optional<Value> ui_state() override
    {
        return capture_ ? logic_summary(*capture_) : Value::bang();
    }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return is_presentation(name);
    }

private:
    DigitalPtr capture_;
};

// ------------------------------------------------------------------ registration

Ports input_ports(PortType out)
{
    return Ports()
        .hot("in", PortType::Any, "sets and outputs; bang outputs")
        .cold("set", PortType::Any, "sets without output")
        .outlet("out", out, "the value");
}

Instance indicator(const char *kind, bool numeric)
{
    return Instance::make<Indicator>(
               Ports().hot("in", numeric ? PortType::Number : PortType::Any, "value to show"),
               numeric ? Value::from(0.0) : Value::bang(), numeric)
        .with_policy(Policy::Any)
        .with_widget(kind);
}

std::size_t attr_count(const Attrs &attrs, const char *name, std::int64_t dflt)
{
    const auto it = attrs.find(name);
    const auto n = it == attrs.end() ? std::nullopt : to_i64(it->second);
    return to_usize(std::max<std::int64_t>(n.value_or(dflt), 1));
}

} // namespace

void register_ui(Registry &r)
{
    const auto doc = [](const char *n, const char *d) { return NodeDoc(n, "ui", d); };

    r.add(doc("button", "Clickable button; outputs bang when clicked or on any input."),
          [](std::span<const Value>, const Attrs &) -> Created {
              return Instance::make<Button>(
                         Ports()
                             .hot("in", PortType::Any, "flash and output bang")
                             .outlet("bang", PortType::Bang, "bang when pressed"))
                  .with_widget("button");
          });
    r.add(doc("message", "Message box: a click (or any input) sends its arguments; `bang` sends a "
                         "bang, several arguments a list.")
              .alias("msg")
              .with_args("<value…>"),
          [](std::span<const Value> args, const Attrs &) -> Created {
              return Instance::make<Message>(
                         Ports()
                             .hot("in", PortType::Any, "any input sends the message")
                             .outlet("out", PortType::Any, "the value"),
                         args)
                  .with_widget("message");
          });
    r.add(doc("scope",
              "Oscilloscope: one trace per inlet (numbers are appended, arrays replace). "
              "@samples (default 512) @min @max @trigger (rising edge level) `clear` empties.")
              .with_args("[channels=1]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const auto given = args.empty() ? std::nullopt : to_i64(args[0]);
              const auto n =
                  static_cast<std::size_t>(std::clamp<std::int64_t>(given.value_or(1), 1, 4));
              Ports p;
              for (std::size_t i = 0; i < n; ++i)
                  p = p.hot("ch" + std::to_string(i), PortType::Any,
                            "channel " + std::to_string(i) + ": number, array or clear");
              const auto samples = static_cast<std::size_t>(
                  std::clamp(attr_f64(attrs, "samples").value_or(512.0), 16.0, 65536.0));
              return Instance::make<Scope>(std::move(p), n, samples)
                  .with_policy(Policy::Any)
                  .with_widget("scope");
          });
    r.add(doc("note", "Text note in Markdown: @text \"# Title\\nbody\" (or the arguments). Drawn "
                      "under the other objects. @size w h @tone text|weak|dim"),
          [](std::span<const Value>, const Attrs &) -> Created {
              return Instance::make<Note>(Ports()).with_widget("note");
          });
    r.add(doc("toggle", "On/off switch. Bang flips, numbers set (non-zero = on).").alias("tgl"),
          [](std::span<const Value> args, const Attrs &) -> Created {
              const bool on = !args.empty() && args[0].is_truthy();
              return Instance::make<Toggle>(Ports()
                                                .hot("in", PortType::Any, "bang flips, number sets")
                                                .outlet("state", PortType::Bool, "true when on"),
                                            on)
                  .with_widget("toggle");
          });
    r.add(doc("valve", "Gate with a switch: messages on the left pass only while it is open. A "
                       "click flips it; right: bang flips, a number sets (non-zero = open).")
              .alias("gatebutton")
              .with_args("[open=0]"),
          [](std::span<const Value> args, const Attrs &) -> Created {
              const bool open = !args.empty() && args[0].is_truthy();
              return Instance::make<Valve>(
                         Ports()
                             .hot("in", PortType::Any, "passes while open")
                             .cold("open", PortType::Any, "bang flips, number sets")
                             .outlet("out", PortType::Any, "the value"),
                         open)
                  .with_policy(Policy::Any)
                  .with_widget("valve");
          });
    struct RangedDef
    {
        const char *name;
        const char *description;
        std::optional<std::pair<double, double>> range;
    };
    for (const RangedDef &def :
         {RangedDef{"number", "Number box: drag or type to change. @min @max @int @decimals @unit",
                    std::nullopt},
          RangedDef{"slider", "Slider (default 0..1). @min @max @int @orient vertical|horizontal",
                    std::pair{0.0, 1.0}},
          RangedDef{"knob", "Rotary knob (default 0..1). @min @max @int", std::pair{0.0, 1.0}}}) {
        r.add(doc(def.name, def.description).with_args("[initial]"),
              [def](std::span<const Value> args, const Attrs &attrs) -> Created {
                  auto node = std::make_unique<Ranged>(args, attrs, def.range);
                  const PortType out = node->is_int() ? PortType::Int : PortType::Float;
                  return Instance(std::move(node), input_ports(out)).with_widget(def.name);
              });
    }
    r.add(doc("textedit",
              "Text field; outputs the text on Enter. Input sets the text, bang outputs it."),
          [](std::span<const Value> args, const Attrs &) -> Created {
              std::string text;
              for (std::size_t i = 0; i < args.size(); ++i) {
                  if (i > 0)
                      text += ' ';
                  text += to_string(args[i]);
              }
              return Instance::make<TextEdit>(
                         Ports()
                             .hot("in", PortType::Any, "set text; bang outputs")
                             .outlet("text", PortType::String, "the text, on Enter"),
                         std::move(text))
                  .with_widget("textedit");
          });
    for (const auto &[name, desc] :
         {std::pair{"menu",
                    "Drop-down menu of the arguments. Outputs index (left) and item (right)."},
          std::pair{"radio",
                    "Radio buttons for the arguments. Outputs index (left) and item (right)."}}) {
        r.add(doc(name, desc).with_args("<item>…"),
              [name](std::span<const Value> args, const Attrs &) -> Created {
                  if (args.empty())
                      return std::unexpected("at least one item expected");
                  return Instance::make<Choice>(
                             Ports()
                                 .hot("in", PortType::Any, "index, item, or bang to re-send")
                                 .outlet("index", PortType::Int, "number of the item, from 0")
                                 .outlet("item", PortType::Any, "the item itself"),
                             std::vector<Value>(args.begin(), args.end()))
                      .with_widget(name);
              });
    }
    r.add(doc("display", "Shows the last input as text. @unit @decimals"),
          [](std::span<const Value>, const Attrs &) -> Created {
              return indicator("display", false);
          });
    r.add(doc("led", "Lamp: lit for non-zero / true input. @color"),
          [](std::span<const Value>, const Attrs &) -> Created {
              return Instance::make<Indicator>(
                         Ports().hot("in", PortType::Any, "truthy lights the LED"),
                         Value::from(false), false)
                  .with_policy(Policy::Any)
                  .with_widget("led");
          });
    r.add(
        doc("gauge", "Needle gauge. @min @max (default 0..1) @unit @decimals"),
        [](std::span<const Value>, const Attrs &) -> Created { return indicator("gauge", true); });
    r.add(doc("bar", "Level bar. @min @max (default 0..1) @orient vertical|horizontal"),
          [](std::span<const Value>, const Attrs &) -> Created { return indicator("bar", true); });
    r.add(
        doc("table", "Shows a list or array as rows."),
        [](std::span<const Value>, const Attrs &) -> Created { return indicator("table", false); });
    r.add(doc("logic", "Shows a logic-analyzer capture: one row per channel plus decoder "
                       "annotations. clear empties."),
          [](std::span<const Value>, const Attrs &) -> Created {
              return Instance::make<Logic>(
                         Ports().hot("in", PortType::Any, "capture (digital) or clear"))
                  .with_widget("logic");
          });
    r.add(doc("chart", "Strip chart: one series per inlet, keeps @span seconds (default 10). "
                       "`clear` empties. @min @max fix the scale. `dump` sends the points kept "
                       "out of the outlet: `[times values]`, two arrays (times in seconds of the "
                       "engine's clock); `dump values` or `dump times` only one of them; with "
                       "several series a list of these, one per series.")
              .with_args("[series=1] [@keep span|all]"),
          [](std::span<const Value> args, const Attrs &attrs) -> Created {
              const auto given = args.empty() ? std::nullopt : to_i64(args[0]);
              const auto n =
                  static_cast<std::size_t>(std::clamp<std::int64_t>(given.value_or(1), 1, 8));
              Ports p;
              for (std::size_t i = 0; i < n; ++i)
                  p = p.hot(std::to_string(i), PortType::Any,
                            "series " + std::to_string(i) + ": number, clear or dump");
              p = p.outlet("data", PortType::Any,
                           "on dump: [times values] arrays (a list of them for several series)");
              const double span = std::fmax(attr_f64(attrs, "span").value_or(10.0), 0.001);
              const auto keep = attrs.find("keep");
              return Instance::make<Chart>(std::move(p), n, span,
                                           keep != attrs.end() && keeps_all(keep->second))
                  .with_policy(Policy::Any)
                  .with_widget("chart");
          });
    r.add(doc("plot", "Plots an array, waveform or list of numbers. @min @max fix the scale."),
          [](std::span<const Value>, const Attrs &) -> Created {
              return Instance::make<Plot>(
                         Ports().hot("in", PortType::Any, "array, waveform or list of numbers"))
                  .with_widget("plot");
          });
    r.add(doc("xy", "XY trail of `x y` points (keeps @points, default 1000). `clear` empties."),
          [](std::span<const Value>, const Attrs &attrs) -> Created {
              return Instance::make<Xy>(Ports().hot("in", PortType::Any, "`x y` or clear"),
                                        attr_count(attrs, "points", 1000))
                  .with_widget("xy");
          });
    r.add(doc("histogram",
              "Histogram of incoming numbers or of an array. @bins (20) @min @max @window"),
          [](std::span<const Value>, const Attrs &attrs) -> Created {
              const std::size_t bins = std::min<std::size_t>(attr_count(attrs, "bins", 20), 1000);
              return Instance::make<Histogram>(
                         Ports().hot("in", PortType::Any, "number, array, or clear"),
                         attr_count(attrs, "window", 10'000), bins, attr_f64(attrs, "min"),
                         attr_f64(attrs, "max"))
                  .with_widget("histogram");
          });
    r.add(doc("textlog", "Shows the last inputs as lines of text (@lines, default 100). `clear` "
                         "empties."),
          [](std::span<const Value>, const Attrs &attrs) -> Created {
              return Instance::make<TextLog>(Ports().hot("in", PortType::Any, "anything"),
                                             attr_count(attrs, "lines", 100))
                  .with_widget("textlog");
          });
}

} // namespace hy::nodes_std
