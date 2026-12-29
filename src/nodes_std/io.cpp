#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

class Print final : public Node
{
public:
    explicit Print(std::string prefix)
        : prefix_(std::move(prefix))
    {}
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        ctx.post(prefix_ + ": " + to_string(v));
    }

private:
    std::string prefix_;
};

class Bang final : public Node
{
public:
    void fire(Ctx &ctx, std::size_t) override { ctx.emit(0, Value::bang()); }
};

class LoadBang final : public Node
{
public:
    void on_start(Ctx &ctx) override { ctx.emit(0, Value::bang()); }
    void fire(Ctx &ctx, std::size_t) override { ctx.emit(0, Value::bang()); }
};

} // namespace

void register_io(Registry &r)
{
    r.add(NodeDoc("print", "io", "Writes every input to the engine log.").with_args("[prefix]"),
          [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              const std::string prefix = args.empty() ? "print" : to_string(args[0]);
              return Instance::make<Print>(Ports().hot("in", PortType::Any, "anything to print"),
                                           prefix)
                  .with_policy(Policy::Any);
          });
    r.add(NodeDoc("bang", "io", "Converts any input to a bang.").alias("b"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Bang>(Ports()
                                              .hot("in", PortType::Any, "anything")
                                              .outlet("bang", PortType::Bang, "bang"));
          });
    r.add(NodeDoc("loadbang", "io",
                  "Sends a bang when the node starts (patch load or creation); also on any input."),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<LoadBang>(Ports()
                                                  .hot("in", PortType::Any, "bang again")
                                                  .outlet("bang", PortType::Bang, "bang"));
          });
}

} // namespace hy::nodes_std
