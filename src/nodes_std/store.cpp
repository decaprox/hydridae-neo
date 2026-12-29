#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

enum class Kind { Float, Int };

std::optional<Value> convert(Kind kind, const Value &v)
{
    if (kind == Kind::Float) {
        const auto x = v.as_f64();
        return x ? std::optional(Value::from(*x)) : std::nullopt;
    }
    const auto i = to_i64(v);
    return i ? std::optional(Value::from(*i)) : std::nullopt;
}

/// Left (hot): a number stores and outputs, a bang outputs. Right (cold): stores.
class Store final : public Node
{
public:
    Store(Kind kind, Value value)
        : kind_(kind)
        , value_(std::move(value))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 0 && value == Value::bang()) {
            ctx.emit(0, value_);
            return;
        }
        auto v = convert(kind_, value);
        if (!v) {
            ctx.error("expected a number, got " + quoted(value));
            return;
        }
        value_ = std::move(*v);
        if (inlet == 0)
            ctx.emit(0, value_);
    }

private:
    Kind kind_;
    Value value_;
};

} // namespace

void register_store(Registry &r)
{
    struct Def
    {
        const char *name, *alias;
        Kind kind;
        PortType ty;
    };
    for (const Def d : {Def{"float", "f", Kind::Float, PortType::Float},
                        Def{"int", "i", Kind::Int, PortType::Int}}) {
        r.add(NodeDoc(d.name, "store",
                      std::string("Remembers ") +
                          (d.kind == Kind::Int ? "an integer" : "a number") +
                          ". Left: a number is stored and sent, a bang sends the stored one. "
                          "Right: a number is stored without sending.")
                  .alias(d.alias)
                  .with_args("[initial=0]"),
              [d](std::span<const Value> args,
                  const Attrs &) -> std::expected<Instance, std::string> {
                  const Value init = args.empty() ? Value::from(0) : args[0];
                  auto value = convert(d.kind, init);
                  if (!value)
                      return std::unexpected("initial value must be a number, got " + quoted(init));
                  return Instance::make<Store>(
                      Ports()
                          .hot("in", PortType::Any, "number or bang")
                          .cold("set", PortType::Number, "store without output")
                          .outlet("out", d.ty, "the stored number"),
                      d.kind, std::move(*value));
              });
    }
}

} // namespace hy::nodes_std
