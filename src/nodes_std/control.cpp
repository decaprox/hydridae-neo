// Control structures: `iter`, `for`, `uzi`, `while`, `case`.
//
// Everything runs inside one cascade, depth first (ADR-0002): the loop body of `for` finishes for
// one value before the next is sent. Outlets fire right to left, so the `done` and `index` outlets
// are on the right of the values they accompany.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

#include "common.hpp"
#include "hy/core/text.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

/// Iterations of one run that `for` and `uzi` allow (a typo like `for 0 1e9` must not hang the
/// engine).
constexpr std::uint64_t max_steps = 1'000'000;

/// Rust `str::parse::<f64>` on a trimmed text: `1e3`, `.5`, `+2`, `inf`, `nan`; nullopt otherwise.
std::optional<double> parse_f64(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    if (s.starts_with('+'))
        s.remove_prefix(1);
    if (s.empty() || s.front() == '+')
        return std::nullopt;
    double v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ptr != s.data() + s.size())
        return std::nullopt;
    if (r.ec == std::errc::result_out_of_range) {
        const std::size_t e = s.find_first_of("eE");
        const bool underflow = e != std::string_view::npos && e + 1 < s.size() && s[e + 1] == '-';
        const double mag = underflow ? 0.0 : std::numeric_limits<double>::infinity();
        return s.front() == '-' ? -mag : mag;
    }
    if (r.ec != std::errc())
        return std::nullopt;
    return v;
}

// ----------------------------------------------------------------------------------- iter

/// Elements of a list or array; any other value is one element.
std::vector<Value> elements(const Value &v)
{
    if (const auto *l = v.get_if<ListPtr>())
        return **l;
    if (const auto *a = v.get_if<Array>()) {
        std::vector<Value> out;
        for (std::size_t i = 0; i < a->size(); ++i)
            if (const auto x = a->get_f64(i))
                out.push_back(Value::from(*x));
        return out;
    }
    if (v == Value::bang())
        return {};
    return {v};
}

class Iter final : public Node
{
public:
    void fire(Ctx &ctx, std::size_t) override
    {
        const Value *v = ctx.input(0);
        if (!v)
            return;
        const std::vector<Value> items = elements(*v);
        for (std::size_t i = 0; i < items.size(); ++i) {
            ctx.emit(1, Value::from(static_cast<std::int64_t>(i)));
            ctx.emit(0, items[i]);
        }
        ctx.emit(2, Value::bang());
    }
};

// ------------------------------------------------------------------------------------- for

class For final : public Node
{
public:
    For(Value start, Value end, Value step)
        : start_(std::move(start))
        , end_(std::move(end))
        , step_(std::move(step))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        switch (inlet) {
        case 1:
            start_ = std::move(value);
            return;
        case 2:
            end_ = std::move(value);
            return;
        case 3:
            step_ = std::move(value);
            return;
        default:
            run(ctx);
        }
    }

private:
    void run(Ctx &ctx) const
    {
        const auto is_int = [](const Value &v) { return v.get_if<std::int64_t>() != nullptr; };
        const bool all_int = is_int(start_) && is_int(end_) && is_int(step_);
        const auto start = start_.as_f64();
        const auto end = end_.as_f64();
        const auto step = step_.as_f64();
        if (!start || !end || !step) {
            ctx.error("start, end and step must be numbers");
            return;
        }
        if (*step == 0.0) {
            ctx.error("step must not be 0");
            return;
        }
        std::uint64_t steps = 0;
        double i = *start;
        while ((*step > 0.0 && i <= *end) || (*step < 0.0 && i >= *end)) {
            if (++steps > max_steps) {
                ctx.error("more than " + std::to_string(max_steps) +
                          " iterations: check start, end, step");
                break;
            }
            ctx.emit(0, all_int ? Value::from(Value::from(i).to_i64_lossy()) : Value::from(i));
            // computed from the start so that float steps do not drift
            i = *start + *step * static_cast<double>(steps);
        }
        ctx.emit(1, Value::bang());
    }

    Value start_, end_, step_;
};

// ------------------------------------------------------------------------------------- uzi

class Uzi final : public Node
{
public:
    explicit Uzi(std::int64_t count)
        : count_(count)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            count_ = std::max<std::int64_t>(to_i64(value).value_or(0), 0);
            return;
        }
        if (value != Value::bang()) {
            if (const auto n = to_i64(value))
                count_ = std::max<std::int64_t>(*n, 0);
        }
        if (static_cast<std::uint64_t>(count_) > max_steps) {
            ctx.error("more than " + std::to_string(max_steps) + " iterations");
            return;
        }
        for (std::int64_t i = 1; i <= count_; ++i) {
            ctx.emit(2, Value::from(i));
            ctx.emit(0, Value::bang());
        }
        ctx.emit(1, Value::bang());
    }

private:
    std::int64_t count_;
};

// ----------------------------------------------------------------------------------- while

/// `start` runs the body (a bang on the left outlet); the body reports back on `cond`: true runs it
/// again, false ends the loop with a bang on `done`.
class While final : public Node
{
public:
    explicit While(std::uint64_t max)
        : max_(max)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 0) {
            running_ = true;
            count_ = 1;
            ctx.emit(0, Value::bang());
            return;
        }
        if (!running_)
            return;
        if (!value.is_truthy()) {
            running_ = false;
            ctx.emit(1, Value::bang());
        } else if (count_ >= max_) {
            running_ = false;
            ctx.error("loop stopped after " + std::to_string(max_) + " iterations (limit)");
            ctx.emit(1, Value::bang());
        } else {
            ++count_;
            ctx.emit(0, Value::bang());
        }
    }

private:
    std::uint64_t max_, count_ = 0;
    bool running_ = false;
};

// ------------------------------------------------------------------------------------ case

std::optional<std::string> text_of(const Value &v)
{
    if (const Symbol *s = v.get_if<Symbol>())
        return std::string(s->view());
    if (const auto *s = v.get_if<StringPtr>())
        return **s;
    return std::nullopt;
}

struct Pattern
{
    enum class Kind { Any, Eq, Ne, Lt, Le, Gt, Ge, Range } kind = Kind::Any;
    Value value;         // Eq, Ne
    double a = 0, b = 0; // Lt..Ge: a; Range: a..b

    static Pattern parse(const Value &v)
    {
        const auto t = text_of(v);
        if (!t)
            return {Kind::Eq, v};
        if (*t == "*")
            return {};
        struct Prefix
        {
            std::string_view text;
            Kind kind;
        };
        for (const Prefix p : {Prefix{"<=", Kind::Le}, Prefix{">=", Kind::Ge},
                               Prefix{"<", Kind::Lt}, Prefix{">", Kind::Gt}}) {
            if (t->starts_with(p.text))
                if (const auto n = parse_f64(std::string_view(*t).substr(p.text.size())))
                    return {p.kind, {}, *n, 0};
        }
        if (t->starts_with("!="))
            return {Kind::Ne, parse_atom(std::string_view(*t).substr(2))};
        if (const auto dots = t->find(".."); dots != std::string::npos) {
            const auto a = parse_f64(std::string_view(*t).substr(0, dots));
            const auto b = parse_f64(std::string_view(*t).substr(dots + 2));
            if (a && b)
                return {Kind::Range, {}, std::fmin(*a, *b), std::fmax(*a, *b)};
        }
        return {Kind::Eq, v};
    }

    static std::string label(const Value &original)
    {
        const auto t = text_of(original);
        return t ? *t : to_string(original);
    }

    static bool same(const Value &a, const Value &v)
    {
        if (a.is_number() && v.is_number())
            return a.as_f64() == v.as_f64();
        const auto x = text_of(a);
        const auto y = text_of(v);
        if (x && y)
            return *x == *y;
        return a == v;
    }

    bool matches(const Value &v) const
    {
        const auto x = v.as_f64();
        switch (kind) {
        case Kind::Any:
            return true;
        case Kind::Eq:
            return same(value, v);
        case Kind::Ne:
            return !same(value, v);
        case Kind::Lt:
            return x && *x < a;
        case Kind::Le:
            return x && *x <= a;
        case Kind::Gt:
            return x && *x > a;
        case Kind::Ge:
            return x && *x >= a;
        case Kind::Range:
            return x && *x >= a && *x <= b;
        }
        return false;
    }
};

class Case final : public Node
{
public:
    Case(std::vector<Pattern> patterns, bool all)
        : patterns_(std::move(patterns))
        , all_(all)
    {}
    void fire(Ctx &ctx, std::size_t) override
    {
        const Value *in = ctx.input(0);
        if (!in)
            return;
        const Value v = *in;
        bool hit = false;
        for (std::size_t i = 0; i < patterns_.size(); ++i) {
            if (patterns_[i].matches(v)) {
                hit = true;
                ctx.emit(i, v);
                if (!all_)
                    return;
            }
        }
        if (!hit)
            ctx.emit(patterns_.size(), v);
    }

private:
    std::vector<Pattern> patterns_;
    bool all_;
};

} // namespace

void register_control(Registry &r)
{
    r.add(NodeDoc(
              "iter", "flow",
              "Sends the elements of a list or array one by one (index on the right outlet first), "
              "then a bang on `done`. Any other value is one element."),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Iter>(
                         Ports()
                             .hot("list", PortType::Any, "list or array")
                             .outlet("item", PortType::Any, "the item")
                             .outlet("index", PortType::Int, "0-based, before the item")
                             .outlet("done", PortType::Bang, "after the last element"))
                  .with_policy(Policy::Any);
          });
    r.add(NodeDoc(
              "for", "flow",
              "On bang sends start, start+step, ... up to end (inclusive), then a bang on `done`. "
              "Integers stay integers; a negative step counts down.")
              .with_args("[start=0] [end=9] [step=1]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              const auto arg = [&args](std::size_t i, std::int64_t d) {
                  return i < args.size() ? args[i] : Value::from(d);
              };
              return Instance::make<For>(
                  Ports()
                      .hot("bang", PortType::Any, "runs the loop")
                      .cold("start", PortType::Number, "first number")
                      .cold("end", PortType::Number, "last number, included")
                      .cold("step", PortType::Number, "difference, may be negative")
                      .outlet("i", PortType::Number, "the numbers")
                      .outlet("done", PortType::Bang, "after the last value"),
                  arg(0, 0), arg(1, 9), arg(2, 1));
          });
    r.add(
        NodeDoc(
            "uzi", "flow",
            "Sends N bangs (1-based index on the right outlet before each), then a bang on `done`. "
            "A number on the left inlet sets N and runs.")
            .with_args("[count=1]"),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            const std::int64_t count =
                std::max<std::int64_t>(args.empty() ? 1 : to_i64(args[0]).value_or(1), 0);
            return Instance::make<Uzi>(
                Ports()
                    .hot("run", PortType::Any, "bang runs, a number sets N and runs")
                    .cold("count", PortType::Number, "N, without running")
                    .outlet("bang", PortType::Bang, "N bangs")
                    .outlet("done", PortType::Bang, "bang after the last one")
                    .outlet("index", PortType::Int, "1..N, before each bang"),
                count);
        });
    r.add(
        NodeDoc(
            "while", "flow",
            "A loop through the patch: `start` sends a bang to the body; the body reports back on "
            "`cond` - true repeats, false ends with a bang on `done`. The argument limits the "
            "iterations.")
            .with_args("[max-iterations=10000]"),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            std::uint64_t max = 10'000;
            if (!args.empty()) {
                if (const auto m = to_i64(args[0]); m && *m > 0)
                    max = static_cast<std::uint64_t>(*m);
            }
            return Instance::make<While>(
                       Ports()
                           .hot("start", PortType::Any, "begins the loop")
                           .hot("cond", PortType::Any, "true: run the body again; false: finish")
                           .outlet("body", PortType::Bang, "once per iteration")
                           .outlet("done", PortType::Bang, "bang after the last one"),
                       max)
                .with_policy(Policy::Any);
        });
    r.add(
        NodeDoc(
            "case", "flow",
            "Branches on the input: it goes to the outlet of the first matching pattern, or to the "
            "last outlet. Patterns: a value, `<5` `<=5` `>5` `>=5`, `!=x`, `1..5` (inclusive "
            "range), `*` (anything). @all sends to every matching outlet.")
            .with_args("<pattern>\xe2\x80\xa6"),
        [](std::span<const Value> args,
           const Attrs &attrs) -> std::expected<Instance, std::string> {
            if (args.empty())
                return std::unexpected("at least one pattern expected");
            std::vector<Pattern> patterns;
            Ports p = Ports().hot("in", PortType::Any, "value to sort");
            for (const Value &a : args) {
                patterns.push_back(Pattern::parse(a));
                p = p.outlet(Pattern::label(a), PortType::Any, "input when it matches");
            }
            p = p.outlet("else", PortType::Any, "input matching no pattern");
            const auto all = attrs.find("all");
            return Instance::make<Case>(std::move(p), std::move(patterns),
                                        all != attrs.end() && all->second.is_truthy())
                .with_policy(Policy::Any);
        });
}

} // namespace hy::nodes_std
