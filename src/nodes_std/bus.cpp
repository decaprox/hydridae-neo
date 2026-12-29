#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

/// The bus or variable name a value stands for.
std::string name_of(const Value &v)
{
    if (const Symbol *s = v.get_if<Symbol>())
        return std::string(s->view());
    if (const auto *s = v.get_if<StringPtr>())
        return **s;
    return to_string(v);
}

/// Left (hot): the value goes to every `receive` of the name. Right (cold): the name.
class Send final : public Node
{
public:
    explicit Send(std::optional<std::string> name)
        : name_(std::move(name))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            name_ = name_of(value);
            return;
        }
        if (name_)
            ctx.send_bus(*name_, std::move(value));
        else
            ctx.error("no bus name: give one as an argument or on the right inlet");
    }

private:
    std::optional<std::string> name_;
};

/// Outputs what was sent to its name. The inlet changes the name.
class Receive final : public Node
{
public:
    explicit Receive(std::optional<std::string> name)
        : name_(std::move(name))
    {}
    void on_start(Ctx &ctx) override
    {
        if (name_)
            ctx.listen(*name_);
    }
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (name_) {
            ctx.unlisten(*name_);
            name_.reset();
        }
        std::string name = name_of(value);
        ctx.listen(name);
        name_ = std::move(name);
    }
    void on_named(Ctx &ctx, std::string_view, Value value) override
    {
        ctx.emit(0, std::move(value));
    }

private:
    std::optional<std::string> name_;
};

/// A variable shared by every `value` node of the name. Bang outputs it, anything else sets it.
class Variable final : public Node
{
public:
    explicit Variable(std::string name)
        : name_(std::move(name))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        if (value == Value::bang()) {
            const Value *v = ctx.var(name_);
            ctx.emit(0, v ? *v : Value::from(0));
        } else {
            ctx.set_var(name_, std::move(value));
        }
    }

private:
    std::string name_;
};

} // namespace

void register_bus(Registry &r)
{
    r.add(NodeDoc(
              "send", "flow",
              "Sends the input to every `receive` of the same name, without a connection. The name "
              "is an argument or comes in on the right inlet.")
              .alias("s")
              .with_args("[name]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              std::optional<std::string> name;
              if (!args.empty())
                  name = name_of(args[0]);
              return Instance::make<Send>(Ports()
                                              .hot("in", PortType::Any, "sent to the receivers")
                                              .cold("name", PortType::Any, "bus name"),
                                          std::move(name));
          });
    r.add(NodeDoc("receive", "flow",
                  "Outputs what `send` sent to its name. A name on the inlet changes it.")
              .alias("r")
              .with_args("[name]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              std::optional<std::string> name;
              if (!args.empty())
                  name = name_of(args[0]);
              return Instance::make<Receive>(Ports()
                                                 .cold("name", PortType::Any, "bus name")
                                                 .outlet("out", PortType::Any, "the value"),
                                             std::move(name));
          });
    r.add(NodeDoc(
              "value", "flow",
              "A variable shared by all `value` nodes of the same name: bang outputs it (0 if not "
              "set), anything else sets it without output. Cleared when a patch is loaded.")
              .alias("v")
              .with_args("<name>"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              if (args.empty())
                  return std::unexpected("a variable name is expected");
              return Instance::make<Variable>(
                  Ports()
                      .hot("in", PortType::Any, "bang outputs, a value sets")
                      .outlet("out", PortType::Any, "the value"),
                  name_of(args[0]));
          });
}

} // namespace hy::nodes_std
