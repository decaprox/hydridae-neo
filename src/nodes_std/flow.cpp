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
    Ports p = Ports().hot("in", PortType::Any, "any value");
    for (const Value &k : keys)
        p = p.outlet(to_string(k), PortType::Any, std::string(what) + " `" + to_string(k) + "`");
    return p.outlet("else", PortType::Any, "unmatched input");
}

// -------------------------------------------------------------------------------------- route

/// One value from the tail of a list (02 §2.2).
Value rest_of(std::span<const Value> items)
{
    return Value::rest_of(items);
}

class Route final : public Node
{
public:
    explicit Route(std::vector<Value> keys)
        : keys_(std::move(keys))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        Value head = value;
        Value rest = Value::bang();
        if (const auto *l = value.get_if<ListPtr>(); l && !(*l)->empty()) {
            head = (**l)[0];
            rest = rest_of(std::span<const Value>(**l).subspan(1));
        }
        for (std::size_t i = 0; i < keys_.size(); ++i) {
            if (loose_eq(keys_[i], head)) {
                ctx.emit(i, std::move(rest));
                return;
            }
        }
        ctx.emit(keys_.size(), std::move(value));
    }

private:
    std::vector<Value> keys_;
};

// --------------------------------------------------------------------------------------- gate

/// Left (cold): 0 closes, k opens outlet k. Right (hot): data.
class Gate final : public Node
{
public:
    Gate(std::int64_t open, std::int64_t outlets)
        : open_(open)
        , outlets_(outlets)
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 0) {
            if (const auto k = to_i64(value))
                open_ = std::clamp<std::int64_t>(*k, 0, outlets_);
            else
                ctx.error("gate control must be a number, got " + quoted(value));
        } else if (open_ > 0) {
            ctx.emit(static_cast<std::size_t>(open_ - 1), std::move(value));
        }
    }

private:
    std::int64_t open_, outlets_;
};

// ----------------------------------------------------------------------------- pack / unpack

class Pack final : public Node
{
public:
    explicit Pack(std::vector<Value> init)
        : init_(std::move(init))
    {}
    void on_start(Ctx &ctx) override
    {
        for (std::size_t i = 0; i < init_.size(); ++i)
            ctx.set_input(i, init_[i]);
    }
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 0 && value == Value::bang())
            fire(ctx, 0);
        else if (ctx.accept(inlet, std::move(value)))
            fire(ctx, inlet);
    }
    void fire(Ctx &ctx, std::size_t) override
    {
        std::vector<Value> items;
        for (std::size_t i = 0; i < init_.size(); ++i) {
            const Value *v = ctx.input(i);
            items.push_back(v ? *v : Value::from(0));
        }
        ctx.emit(0, Value::list(std::move(items)));
    }

private:
    std::vector<Value> init_;
};

class Unpack final : public Node
{
public:
    explicit Unpack(std::size_t n)
        : n_(n)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (const auto *l = value.get_if<ListPtr>()) {
            const std::size_t count = std::min(n_, (*l)->size());
            for (std::size_t i = count; i-- > 0;) // right to left
                ctx.emit(i, (**l)[i]);
        } else {
            ctx.emit(0, std::move(value));
        }
    }

private:
    std::size_t n_;
};

// --------------------------------------------------------------------------------------- change

class Change final : public Node
{
public:
    explicit Change(std::optional<Value> initial)
        : last_(std::move(initial))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (last_ && loose_eq(*last_, value))
            return;
        last_ = value;
        ctx.emit(0, std::move(value));
    }

private:
    std::optional<Value> last_;
};

// ------------------------------------------------------------------------------- get / join

/// Takes a field of a dict (by key) or an element of a list (by index, negative from the end).
class Get final : public Node
{
public:
    explicit Get(Value key)
        : key_(std::move(key))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            key_ = std::move(value);
            return;
        }
        std::optional<Value> found;
        if (const auto *d = value.get_if<DictPtr>()) {
            const auto it = (*d)->find(Symbol::intern(to_string(key_)));
            if (it != (*d)->end())
                found = it->second;
        } else if (const auto *l = value.get_if<ListPtr>()) {
            if (auto i = key_.as_i64()) {
                const auto len = static_cast<std::int64_t>((*l)->size());
                if (*i < 0)
                    *i += len;
                if (*i >= 0 && *i < len)
                    found = (**l)[static_cast<std::size_t>(*i)];
            }
        }
        if (found)
            ctx.emit(0, std::move(*found));
        else
            ctx.emit(1, std::move(value));
    }

private:
    Value key_;
};

std::string text_of(const Value &v)
{
    if (const auto *s = v.get_if<StringPtr>())
        return **s;
    return to_string(v);
}

/// Joins a list into one string (`192.168.1.5 9000` -> `192.168.1.5:9000` with `join :`).
class Join final : public Node
{
public:
    explicit Join(std::string sep)
        : sep_(std::move(sep))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            sep_ = to_string(value);
            return;
        }
        std::string text;
        if (const auto *l = value.get_if<ListPtr>()) {
            bool first = true;
            for (const Value &v : **l) {
                if (!first)
                    text += sep_;
                first = false;
                text += text_of(v);
            }
        } else {
            text = text_of(value);
        }
        ctx.emit(0, Value::symbol(text));
    }

private:
    std::string sep_;
};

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

std::string port_text(const Conv &c)
{
    switch (c.kind) {
    case Conv::Kind::Bang:
        return "a bang";
    case Conv::Kind::Float:
        return "the input as a number";
    case Conv::Kind::Int:
        return "the input as an integer";
    case Conv::Kind::Symbol:
        return "the input as a word";
    case Conv::Kind::List:
        return "the input as a list";
    case Conv::Kind::Any:
        return "the input as it is";
    case Conv::Kind::Const:
        return "always " + to_string(c.constant);
    }
    return {};
}

} // namespace

void register_flow_rest(Registry &r);

void register_flow(Registry &r)
{
    register_flow_rest(r);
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
            Ports p = Ports().hot("in", PortType::Any, "any value");
            for (std::size_t i = 0; i < convs.size(); ++i)
                p = p.outlet(std::to_string(i), convs[i].port_type(), port_text(convs[i]));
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
                                               .outlet("count", PortType::Int, "the count")
                                               .outlet("wrap", PortType::Bang, "on wrap-around"),
                                           min, max);
        });
}

void register_flow_rest(Registry &r)
{
    r.add(NodeDoc(
              "get", "flow",
              "Field of a dict by key, or list element by index (negative from the end); not found "
              "\xe2\x86\x92 right outlet.")
              .with_args("<key or index>"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              if (args.empty())
                  return std::unexpected("key or index expected");
              return Instance::make<Get>(
                  Ports()
                      .hot("in", PortType::Any, "dict or list")
                      .cold("key", PortType::Any, "key or index, stored")
                      .outlet("value", PortType::Any, "what was found")
                      .outlet("missing", PortType::Any, "input when not found"),
                  args[0]);
          });
    r.add(NodeDoc("join", "flow", "Joins a list into one symbol with a separator (default space).")
              .with_args("[separator]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              const std::string sep = args.empty() ? " " : text_of(args[0]);
              return Instance::make<Join>(
                  Ports()
                      .hot("list", PortType::Any, "the list")
                      .cold("separator", PortType::Any, "text between the items")
                      .outlet("text", PortType::Symbol, "the joined text"),
                  sep);
          });
    r.add(NodeDoc(
              "route", "flow",
              "Routes a list by its first element: matching outlet gets the rest, last outlet gets "
              "the rest.")
              .with_args("<key>\xe2\x80\xa6"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              if (args.empty())
                  return std::unexpected("at least one key expected");
              return Instance::make<Route>(keyed_ports(args, "rest of messages starting with"),
                                           std::vector<Value>(args.begin(), args.end()));
          });
    r.add(NodeDoc("gate", "flow",
                  "Passes the right input to the outlet selected by the left input (0 = closed). "
                  "Used as a "
                  "switch: the control picks the branch.")
              .alias("switch")
              .with_args("[outlets=1] [initial=0]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              const std::int64_t n =
                  std::max<std::int64_t>(args.size() > 0 ? args[0].as_i64().value_or(1) : 1, 1);
              const std::int64_t open = std::clamp<std::int64_t>(
                  args.size() > 1 ? args[1].as_i64().value_or(0) : 0, 0, n);
              Ports p = Ports()
                            .cold("control", PortType::Number, "0 closes, k opens outlet k")
                            .hot("data", PortType::Any, "value to pass on");
              for (std::int64_t i = 1; i <= n; ++i)
                  p = p.outlet(std::to_string(i), PortType::Any,
                               "open when the control is " + std::to_string(i));
              return Instance::make<Gate>(std::move(p), open, n);
          });
    r.add(NodeDoc("pack", "flow",
                  "Combines inputs into a list. Left inlet outputs, others store; bang re-sends.")
              .with_args("[initial\xe2\x80\xa6]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              std::vector<Value> init(args.begin(), args.end());
              if (init.empty())
                  init = {Value::from(0), Value::from(0)};
              Ports p = Ports().hot("0", PortType::Any, "element 0, outputs the list");
              for (std::size_t i = 1; i < init.size(); ++i)
                  p = p.cold(std::to_string(i), PortType::Any, "element " + std::to_string(i));
              p = p.outlet("list", PortType::List, "the list");
              return Instance::make<Pack>(std::move(p), std::move(init));
          });
    r.add(NodeDoc("unpack", "flow", "Splits a list to outlets, right to left.")
              .with_args("[placeholder\xe2\x80\xa6] (one outlet per argument, default 2)"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              const std::size_t n = args.empty() ? 2 : args.size();
              Ports p = Ports().hot("list", PortType::Any, "the list");
              for (std::size_t i = 0; i < n; ++i)
                  p = p.outlet(std::to_string(i), PortType::Any, "item " + std::to_string(i));
              return Instance::make<Unpack>(std::move(p), n);
          });
    r.add(NodeDoc("change", "flow", "Passes the input only if it differs from the previous one.")
              .with_args("[initial]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              std::optional<Value> initial;
              if (!args.empty())
                  initial = args[0];
              return Instance::make<Change>(
                  Ports()
                      .hot("in", PortType::Any, "any value")
                      .outlet("out", PortType::Any, "the value, if it is new"),
                  std::move(initial));
          });
}

} // namespace hy::nodes_std
