#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

// ---------------------------------------------------------------------------------- trigger

/// What a `trigger` outlet converts its input to: `b f i s l a` or a constant.
struct Conv
{
    enum class Kind { Bang, Float, Int, Symbol, List, Any, Const } kind = Kind::Any;
    Value constant;

    static Conv parse(const Value &v)
    {
        if (const Symbol *s = v.get_if<Symbol>()) {
            const std::string_view t = s->view();
            if (t == "b")
                return {Kind::Bang, {}};
            if (t == "f")
                return {Kind::Float, {}};
            if (t == "i")
                return {Kind::Int, {}};
            if (t == "s")
                return {Kind::Symbol, {}};
            if (t == "l")
                return {Kind::List, {}};
            if (t == "a")
                return {Kind::Any, {}};
        }
        return {Kind::Const, v};
    }

    PortType port_type() const
    {
        switch (kind) {
        case Kind::Bang:
            return PortType::Bang;
        case Kind::Float:
            return PortType::Float;
        case Kind::Int:
            return PortType::Int;
        case Kind::Symbol:
            return PortType::Symbol;
        case Kind::List:
            return PortType::List;
        case Kind::Any:
        case Kind::Const:
            return PortType::Any;
        }
        return PortType::Any;
    }

    std::expected<Value, std::string> apply(const Value &v) const
    {
        Value first = v;
        if (const auto *l = v.get_if<ListPtr>())
            first = (*l)->empty() ? Value::bang() : (**l)[0];
        switch (kind) {
        case Kind::Bang:
            return Value::bang();
        case Kind::Float: {
            const auto x = first.as_f64();
            if (!x)
                return std::unexpected("cannot convert " + quoted(v) + " to float");
            return Value::from(*x);
        }
        case Kind::Int: {
            const auto x = to_i64(first);
            if (!x)
                return std::unexpected("cannot convert " + quoted(v) + " to int");
            return Value::from(*x);
        }
        case Kind::Symbol:
            if (first.get_if<Symbol>())
                return first;
            return Value::symbol(to_string(first));
        case Kind::List:
            if (v.get_if<ListPtr>())
                return v;
            if (v == Value::bang())
                return Value::list({});
            return Value::list({v});
        case Kind::Any:
            return v;
        case Kind::Const:
            return constant;
        }
        return v;
    }
};

/// Sends its input to every outlet, right to left, converted per argument.
class Trigger final : public Node
{
public:
    explicit Trigger(std::vector<Conv> convs)
        : convs_(std::move(convs))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        for (std::size_t i = convs_.size(); i-- > 0;) {
            auto v = convs_[i].apply(value);
            if (!v) {
                ctx.error(v.error());
                return;
            }
            ctx.emit(i, std::move(*v));
        }
    }

private:
    std::vector<Conv> convs_;
};

// ----------------------------------------------------------------------------------- select

class Select final : public Node
{
public:
    explicit Select(std::vector<Value> keys)
        : keys_(std::move(keys))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        for (std::size_t i = 0; i < keys_.size(); ++i) {
            if (loose_eq(keys_[i], value)) {
                ctx.emit(i, Value::bang());
                return;
            }
        }
        ctx.emit(keys_.size(), std::move(value));
    }

private:
    std::vector<Value> keys_;
};

Ports keyed_ports(std::span<const Value> keys, std::string_view what)
{
    Ports p = Ports().hot("in", PortType::Any, "");
    for (const Value &k : keys)
        p = p.outlet(to_string(k), PortType::Any, std::string(what) + " `" + to_string(k) + "`");
    return p.outlet("else", PortType::Any, "unmatched input");
}

// ----------------------------------------------------------------------------------- counter

class Counter final : public Node
{
public:
    Counter(std::int64_t min, std::optional<std::int64_t> max)
        : min_(min)
        , max_(max)
        , next_(min)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (const auto n = to_i64(value))
                next_ = *n;
            else
                ctx.error("counter value must be a number, got " + quoted(value));
            return;
        }
        if (const Symbol *s = value.get_if<Symbol>(); s && s->view() == "reset") {
            next_ = min_;
        } else if (value == Value::bang()) {
            ctx.emit(0, Value::from(next_));
            next_ =
                static_cast<std::int64_t>(static_cast<std::uint64_t>(next_) + 1); // wrapping_add
            if (max_ && next_ > *max_) {
                next_ = min_;
                ctx.emit(1, Value::bang());
            }
        } else {
            ctx.error("expected bang or reset, got " + quoted(value));
        }
    }

private:
    std::int64_t min_;
    std::optional<std::int64_t> max_;
    std::int64_t next_;
};

} // namespace

void register_flow(Registry &r)
{
    r.add(
        NodeDoc("trigger", "flow",
                "Sends the input to all outlets right to left. Arguments: b (bang), f, i, s, l "
                "(list), a (anything) or a constant.")
            .alias("t")
            .with_args("<b|f|i|s|l|a|const>\xe2\x80\xa6"),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            std::vector<Conv> convs;
            if (args.empty()) {
                convs = {Conv{Conv::Kind::Bang, {}}, Conv{Conv::Kind::Bang, {}}};
            } else {
                for (const Value &a : args)
                    convs.push_back(Conv::parse(a));
            }
            Ports p = Ports().hot("in", PortType::Any, "");
            for (std::size_t i = 0; i < convs.size(); ++i)
                p = p.outlet(std::to_string(i), convs[i].port_type(), "");
            return Instance::make<Trigger>(std::move(p), std::move(convs)).with_policy(Policy::Any);
        });
    r.add(
        NodeDoc(
            "select", "flow",
            "Bangs the outlet whose argument equals the input; other inputs go to the last outlet.")
            .alias("sel")
            .with_args("<value>\xe2\x80\xa6"),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            if (args.empty())
                return std::unexpected("at least one value expected");
            return Instance::make<Select>(keyed_ports(args, "bang on"),
                                          std::vector<Value>(args.begin(), args.end()));
        });
    r.add(
        NodeDoc("counter", "flow",
                "On bang outputs the count and increments it; wraps from max to min (bang on right "
                "outlet).")
            .with_args("[min=0] [max]"),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            const std::int64_t min = args.size() > 0 ? to_i64(args[0]).value_or(0) : 0;
            const std::optional<std::int64_t> max =
                args.size() > 1 ? to_i64(args[1]) : std::nullopt;
            if (max && *max < min)
                return std::unexpected("max must be >= min");
            return Instance::make<Counter>(Ports()
                                               .hot("in", PortType::Any, "bang or reset")
                                               .cold("set", PortType::Number, "next value")
                                               .outlet("count", PortType::Int, "")
                                               .outlet("wrap", PortType::Bang, "on wrap-around"),
                                           min, max);
        });
}

} // namespace hy::nodes_std
