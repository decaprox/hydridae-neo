// Lists and waveforms (owner, 2026-12-04): `list.*` take any list (of anything) on the left and
// send a list or an item; `wave.*` take a waveform (an array or a list of numbers is a waveform
// with dt 1). The right inlets are cold, set from the arguments first. A bang on the left repeats
// the last result. Numbers in lists and arrays: the `array.*` nodes.
#include <algorithm>
#include <cmath>
#include <functional>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/nodes_std/port_help.hpp"
#include "signal.hpp"

namespace hy::nodes_std {
namespace {

using Result = std::expected<void, std::string>;
using ListFn = std::function<Result(Ctx &, std::vector<Value>, std::span<const Value>)>;

/// The items of a list; anything else is a list of one.
std::vector<Value> items_of(const Value &v)
{
    if (const ListPtr *l = v.get_if<ListPtr>())
        return *l ? **l : std::vector<Value>{};
    return {v};
}

/// An index into `n` items: negative counts from the end; nullopt when outside.
std::optional<std::size_t> index_of(const Value &i, std::size_t n, bool end_ok = false)
{
    const auto x = to_i64(i);
    if (!x)
        return std::nullopt;
    const auto len = static_cast<std::int64_t>(n);
    const std::int64_t k = *x < 0 ? len + *x : *x;
    if (k < 0 || k > len || (k == len && !end_ok))
        return std::nullopt;
    return static_cast<std::size_t>(k);
}

class ListOp final : public Node
{
public:
    ListOp(std::vector<Value> params, ListFn fn, bool bang_runs)
        : params_(std::move(params))
        , fn_(std::move(fn))
        , bang_runs_(bang_runs)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet > 0) {
            params_[inlet - 1] = std::move(value);
            return;
        }
        if (value == Value::bang() && !bang_runs_) {
            if (!last_)
                return;
            value = *last_;
        }
        last_ = value;
        if (auto r = fn_(ctx, items_of(value), params_))
            ctx.clear_error();
        else
            ctx.error(r.error());
    }

private:
    std::vector<Value> params_;
    std::optional<Value> last_;
    ListFn fn_;
    bool bang_runs_; // a bang is an input of its own (list.range), not "again"
};

Instance list_node(std::span<const Value> args, std::vector<std::pair<const char *, Value>> params,
                   std::vector<std::pair<const char *, PortType>> outlets, ListFn fn,
                   bool bang_runs = false)
{
    Ports p = Ports().hot("list", PortType::Any,
                          "a list (anything else is a list of one); bang "
                          "repeats");
    std::vector<Value> values;
    for (std::size_t i = 0; i < params.size(); ++i) {
        p = p.cold(params[i].first, PortType::Any, port_help(params[i].first));
        values.push_back(i < args.size() ? args[i] : params[i].second);
    }
    for (const auto &[name, ty] : outlets)
        p = p.outlet(name, ty, port_help(name));
    return Instance::make<ListOp>(std::move(p), std::move(values), std::move(fn), bang_runs);
}

/// Text to order symbols and strings by; numbers come first, by value.
bool less(const Value &a, const Value &b)
{
    const auto x = a.as_f64(), y = b.as_f64();
    if (x && y)
        return *x < *y;
    if (x != y)
        return x.has_value(); // numbers before the rest
    return to_string(a) < to_string(b);
}

// ---------------------------------------------------------------------------- waveforms

/// A waveform's samples and time base; an array or a numeric list is one with dt 1 from now.
std::optional<std::pair<std::vector<double>, Meta>> wave_of(Ctx &ctx, const Value &v)
{
    auto s = samples(v);
    if (!s)
        return std::nullopt;
    Meta m = s->second.value_or(Meta{ctx.wall_time(), 1.0, std::nullopt});
    return std::pair{std::move(s->first), m};
}

using WaveFn = std::function<Result(Ctx &, std::vector<double>, Meta, std::span<const Value>)>;

class WaveOp final : public Node
{
public:
    WaveOp(std::vector<Value> params, WaveFn fn)
        : params_(std::move(params))
        , fn_(std::move(fn))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet > 0) {
            params_[inlet - 1] = std::move(value);
            return;
        }
        if (value == Value::bang()) {
            if (!last_)
                return;
            value = *last_;
        }
        auto w = wave_of(ctx, value);
        if (!w) {
            ctx.error("expected a waveform, an array or a list of numbers, got " +
                      std::string(value.type_name()));
            return;
        }
        last_ = value;
        if (auto r = fn_(ctx, std::move(w->first), w->second, params_))
            ctx.clear_error();
        else
            ctx.error(r.error());
    }

private:
    std::vector<Value> params_;
    std::optional<Value> last_;
    WaveFn fn_;
};

Instance wave_node(std::span<const Value> args, std::vector<std::pair<const char *, Value>> params,
                   std::vector<std::pair<const char *, PortType>> outlets, WaveFn fn)
{
    Ports p = Ports().hot("wave", PortType::Any,
                          "waveform, array or list of numbers; bang "
                          "repeats");
    std::vector<Value> values;
    for (std::size_t i = 0; i < params.size(); ++i) {
        p = p.cold(params[i].first, PortType::Any, port_help(params[i].first));
        values.push_back(i < args.size() ? args[i] : params[i].second);
    }
    for (const auto &[name, ty] : outlets)
        p = p.outlet(name, ty, port_help(name));
    return Instance::make<WaveOp>(std::move(p), std::move(values), std::move(fn));
}

} // namespace

void register_lists(Registry &r)
{
    using Created = std::expected<Instance, std::string>;
    const auto list = [](std::string_view n, std::string_view d, std::string_view a) {
        return NodeDoc(n, "list", d).with_args(a);
    };
    const PortType any = PortType::Any;

    r.add(list("list.len", "Number of items.", ""),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return list_node(
                  a, {}, {{"len", PortType::Int}},
                  [](Ctx &ctx, std::vector<Value> xs, std::span<const Value>) -> Result {
                      ctx.emit(0, Value::from(static_cast<std::int64_t>(xs.size())));
                      return {};
                  });
          });
    r.add(list("list.get", "Item at an index (negative counts from the end).", "<index>"),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return list_node(
                  a, {{"index", Value::from(std::int64_t{0})}}, {{"item", any}},
                  [](Ctx &ctx, std::vector<Value> xs, std::span<const Value> p) -> Result {
                      const auto i = index_of(p[0], xs.size());
                      if (!i)
                          return std::unexpected("index " + to_string(p[0]) +
                                                 " out of range (length " +
                                                 std::to_string(xs.size()) + ")");
                      ctx.emit(0, xs[*i]);
                      return {};
                  });
          });
    r.add(list("list.set",
               "The list with the item at an index replaced (negative counts from the end).",
               "<index> [item]"),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return list_node(
                  a,
                  {{"index", Value::from(std::int64_t{0})}, {"item", Value::from(std::int64_t{0})}},
                  {{"list", any}},
                  [](Ctx &ctx, std::vector<Value> xs, std::span<const Value> p) -> Result {
                      const auto i = index_of(p[0], xs.size());
                      if (!i)
                          return std::unexpected("index " + to_string(p[0]) +
                                                 " out of range (length " +
                                                 std::to_string(xs.size()) + ")");
                      xs[*i] = p[1];
                      ctx.emit(0, Value::list(std::move(xs)));
                      return {};
                  });
          });
    r.add(list("list.slice", "Items [start, end); negative indices count from the end.",
               "<start> [end]"),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return list_node(
                  a, {{"start", Value::from(std::int64_t{0})}, {"end", Value::bang()}},
                  {{"list", any}},
                  [](Ctx &ctx, std::vector<Value> xs, std::span<const Value> p) -> Result {
                      const auto clampi = [&](const Value &v, std::size_t dflt) {
                          const auto x = to_i64(v);
                          if (!x)
                              return dflt;
                          const auto n = static_cast<std::int64_t>(xs.size());
                          return static_cast<std::size_t>(
                              std::clamp(*x < 0 ? n + *x : *x, std::int64_t{0}, n));
                      };
                      const std::size_t s = clampi(p[0], 0), e = clampi(p[1], xs.size());
                      ctx.emit(0,
                               Value::list(e > s ? std::vector<Value>(
                                                       xs.begin() + static_cast<std::ptrdiff_t>(s),
                                                       xs.begin() + static_cast<std::ptrdiff_t>(e))
                                                 : std::vector<Value>{}));
                      return {};
                  });
          });
    for (const bool front : {false, true})
        r.add(list(front ? "list.prepend" : "list.append",
                   front ? "The item (right) put before the list."
                         : "The item (right) put after the list.",
                   "[item]"),
              [any, front](std::span<const Value> a, const Attrs &) -> Created {
                  return list_node(
                      a, {{"item", Value::from(std::int64_t{0})}}, {{"list", any}},
                      [front](Ctx &ctx, std::vector<Value> xs, std::span<const Value> p) -> Result {
                          if (front)
                              xs.insert(xs.begin(), p[0]);
                          else
                              xs.push_back(p[0]);
                          ctx.emit(0, Value::list(std::move(xs)));
                          return {};
                      });
              });
    r.add(list("list.concat", "The list followed by the items of another (right).", ""),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return list_node(
                  a, {{"other", Value::list({})}}, {{"list", any}},
                  [](Ctx &ctx, std::vector<Value> xs, std::span<const Value> p) -> Result {
                      for (Value &x : items_of(p[0]))
                          xs.push_back(std::move(x));
                      ctx.emit(0, Value::list(std::move(xs)));
                      return {};
                  });
          });
    r.add(list("list.reverse", "The items in the other order.", ""),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return list_node(
                  a, {}, {{"list", any}},
                  [](Ctx &ctx, std::vector<Value> xs, std::span<const Value>) -> Result {
                      std::ranges::reverse(xs);
                      ctx.emit(0, Value::list(std::move(xs)));
                      return {};
                  });
          });
    r.add(list("list.sort",
               "The items in order: numbers by value first, the rest by their text. "
               "@desc from the largest.",
               "[@desc]"),
          [any](std::span<const Value> a, const Attrs &attrs) -> Created {
              const bool desc = attrs.contains("desc") && attrs.at("desc").is_truthy();
              return list_node(
                  a, {}, {{"list", any}},
                  [desc](Ctx &ctx, std::vector<Value> xs, std::span<const Value>) -> Result {
                      std::ranges::stable_sort(xs, less);
                      if (desc)
                          std::ranges::reverse(xs);
                      ctx.emit(0, Value::list(std::move(xs)));
                      return {};
                  });
          });
    r.add(list("list.find", "Index of the first item equal to the one on the right (-1: none).",
               "[item]"),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return list_node(
                  a, {{"item", Value::from(std::int64_t{0})}}, {{"index", PortType::Int}},
                  [](Ctx &ctx, std::vector<Value> xs, std::span<const Value> p) -> Result {
                      const auto it = std::ranges::find(xs, p[0]);
                      ctx.emit(0, Value::from(it == xs.end()
                                                  ? std::int64_t{-1}
                                                  : static_cast<std::int64_t>(it - xs.begin())));
                      return {};
                  });
          });
    r.add(list("list.range",
               "A list of numbers: from start, by step, N of them (a number on the left "
               "is N; bang uses the last).",
               "[N=10] [start=0] [step=1]"),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              std::vector<Value> args(a.begin(), a.end());
              return list_node(
                  {},
                  {{"start", args.size() > 1 ? args[1] : Value::from(std::int64_t{0})},
                   {"step", args.size() > 2 ? args[2] : Value::from(std::int64_t{1})}},
                  {{"list", any}},
                  [n0 = args.empty() ? Value::from(std::int64_t{10}) : args[0]](
                      Ctx &ctx, std::vector<Value> xs, std::span<const Value> p) -> Result {
                      const Value nv = xs.size() == 1 && xs[0].is_number() ? xs[0] : n0;
                      const auto n = to_i64(nv);
                      if (!n || *n < 0 || *n > 10'000'000)
                          return std::unexpected("N must be a count, got " + to_string(nv));
                      const auto s = p[0].as_f64().value_or(0), st = p[1].as_f64().value_or(1);
                      const bool ints = p[0].get_if<std::int64_t>() && p[1].get_if<std::int64_t>();
                      std::vector<Value> out;
                      for (std::int64_t i = 0; i < *n; ++i) {
                          const double v = s + st * static_cast<double>(i);
                          out.push_back(ints ? Value::from(static_cast<std::int64_t>(v))
                                             : Value::from(v));
                      }
                      ctx.emit(0, Value::list(std::move(out)));
                      return {};
                  },
                  true);
          });

    // ------------------------------------------------------------------- waveforms
    const auto wave = [](std::string_view n, std::string_view d, std::string_view a) {
        return NodeDoc(n, "wave", d).with_args(a);
    };
    r.add(wave("wave.info",
               "What a waveform is: its number of samples, dt (s), duration (s), start "
               "(t0, ns since 1970) and unit.",
               ""),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return wave_node(
                  a, {},
                  {{"len", PortType::Int},
                   {"dt", PortType::Float},
                   {"duration", PortType::Float},
                   {"t0", PortType::Int},
                   {"unit", PortType::Symbol}},
                  [](Ctx &ctx, std::vector<double> xs, Meta m, std::span<const Value>) -> Result {
                      // right to left, as a box with several outlets does
                      ctx.emit(4, m.unit ? Value::symbol(std::string(m.unit->view()))
                                         : Value::symbol(""));
                      ctx.emit(3, Value::from(m.t0.ns_since_epoch));
                      ctx.emit(2, Value::from(static_cast<double>(xs.size()) * m.dt));
                      ctx.emit(1, Value::from(m.dt));
                      ctx.emit(0, Value::from(static_cast<std::int64_t>(xs.size())));
                      return {};
                  });
          });
    r.add(wave("wave.samples", "The samples of a waveform as an array (the time base is left out).",
               ""),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return wave_node(
                  a, {}, {{"array", PortType::Array}},
                  [](Ctx &ctx, std::vector<double> xs, Meta, std::span<const Value>) -> Result {
                      ctx.emit(0, to_value(std::move(xs), std::nullopt));
                      return {};
                  });
          });
    r.add(wave("wave.times", "The time of every sample, s from the start, as an array.", ""),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return wave_node(
                  a, {}, {{"array", PortType::Array}},
                  [](Ctx &ctx, std::vector<double> xs, Meta m, std::span<const Value>) -> Result {
                      for (std::size_t i = 0; i < xs.size(); ++i)
                          xs[i] = static_cast<double>(i) * m.dt;
                      ctx.emit(0, to_value(std::move(xs), std::nullopt));
                      return {};
                  });
          });
    r.add(wave("wave.dt",
               "The same samples with another sample period dt (s): a waveform from an "
               "array, or one played faster or slower.",
               "<dt>"),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return wave_node(
                  a, {{"dt", Value::from(1.0)}}, {{"wave", PortType::Waveform}},
                  [](Ctx &ctx, std::vector<double> xs, Meta m, std::span<const Value> p) -> Result {
                      const auto dt = p[0].as_f64();
                      if (!dt || *dt <= 0)
                          return std::unexpected("dt must be a positive number, got " +
                                                 to_string(p[0]));
                      m.dt = *dt;
                      ctx.emit(0, to_value(std::move(xs), m));
                      return {};
                  });
          });
    r.add(wave("wave.slice",
               "The part between two times, s from the start (to the end without the "
               "second); its t0 moves with it.",
               "<from> [to]"),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return wave_node(
                  a, {{"from", Value::from(0.0)}, {"to", Value::bang()}},
                  {{"wave", PortType::Waveform}},
                  [](Ctx &ctx, std::vector<double> xs, Meta m, std::span<const Value> p) -> Result {
                      const double n = static_cast<double>(xs.size());
                      const auto at = [&](const Value &v, double dflt) {
                          const auto t = v.as_f64();
                          return t ? std::clamp(std::round(*t / m.dt), 0.0, n) : dflt;
                      };
                      const auto s = static_cast<std::size_t>(at(p[0], 0));
                      const auto e = static_cast<std::size_t>(at(p[1], n));
                      std::vector<double> out;
                      if (e > s)
                          out.assign(xs.begin() + static_cast<std::ptrdiff_t>(s),
                                     xs.begin() + static_cast<std::ptrdiff_t>(e));
                      m.t0 = m.t0.add_nanos(
                          static_cast<std::int64_t>(static_cast<double>(s) * m.dt * 1e9));
                      ctx.emit(0, to_value(std::move(out), m));
                      return {};
                  });
          });
    r.add(wave("wave.concat",
               "The waveform followed by the samples of another (right), at the "
               "first one's dt.",
               ""),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return wave_node(
                  a, {{"other", Value::list({})}}, {{"wave", PortType::Waveform}},
                  [](Ctx &ctx, std::vector<double> xs, Meta m, std::span<const Value> p) -> Result {
                      if (auto o = samples(p[0]))
                          xs.insert(xs.end(), o->first.begin(), o->first.end());
                      ctx.emit(0, to_value(std::move(xs), m));
                      return {};
                  });
          });
}

} // namespace hy::nodes_std
