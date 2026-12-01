// Helpers shared by the engine tests: a node made of lambdas and a recording log.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "hy/engine/engine.hpp"

namespace hy::test {

inline Value I(std::int64_t i)
{
    return Value::from(i);
}
inline Value F(double d)
{
    return Value::from(d);
}
inline PortRef P(NodeId n, std::uint16_t port = 0)
{
    return PortRef{n, port};
}

/// A node whose callbacks are lambdas; the default on_input is the policy-driven one.
class FnNode final : public Node
{
public:
    std::function<void(Ctx &)> start;
    std::function<void(Ctx &, std::size_t, const Value &)> input; // replaces on_input entirely
    std::function<void(Ctx &, std::size_t)> fire_fn;              // fire() after policy
    std::function<void(Ctx &, std::uint64_t)> timer;
    std::function<void(Ctx &, std::string_view, const Value &)> named;
    std::function<void()> stop;

    void on_start(Ctx &c) override
    {
        if (start)
            start(c);
    }
    void on_input(Ctx &c, std::size_t i, Value v) override
    {
        if (input)
            input(c, i, v);
        else
            Node::on_input(c, i, std::move(v));
    }
    void fire(Ctx &c, std::size_t i) override
    {
        if (fire_fn)
            fire_fn(c, i);
    }
    void on_timer(Ctx &c, std::uint64_t t) override
    {
        if (timer)
            timer(c, t);
    }
    void on_named(Ctx &c, std::string_view b, Value v) override
    {
        if (named)
            named(c, b, v);
    }
    void on_stop() override
    {
        if (stop)
            stop();
    }
};

/// Builds `n_in` hot inlets named i0.. and `n_out` outlets named o0.. of the given type.
inline Ports ports_of(std::size_t n_in, std::size_t n_out, PortType ty = PortType::Any,
                      bool hot = true)
{
    Ports p;
    for (std::size_t i = 0; i < n_in; ++i)
        p.inlets.push_back({"i" + std::to_string(i), ty, hot, {}});
    for (std::size_t i = 0; i < n_out; ++i)
        p.outlets.push_back({"o" + std::to_string(i), ty, false, {}});
    return p;
}

/// Adds an FnNode to the engine; `setup` fills in the callbacks before it starts.
template <class Setup>
NodeId add_fn(Engine &e, std::string_view name, Ports ports, Setup &&setup,
              Policy policy = Policy::HotCold)
{
    auto node = std::make_unique<FnNode>();
    setup(*node);
    Instance inst(std::move(node), std::move(ports));
    inst.policy = policy;
    return e.add_instance(NodeDef(name), std::move(inst));
}

/// Records "name:inlet=value" lines.
struct Log
{
    std::vector<std::string> lines;
    void add(std::string s) { lines.push_back(std::move(s)); }
    bool operator==(const std::vector<std::string> &o) const { return lines == o; }
};

/// A sink: logs every input as "name:inlet=value" (Value text).
inline NodeId add_sink(Engine &e, Log &log, std::string name, std::size_t inlets = 1)
{
    return add_fn(e, name, ports_of(inlets, 0), [&log, name](FnNode &n) {
        n.input = [&log, name](Ctx &, std::size_t i, const Value &v) {
            log.add(name + ":" + std::to_string(i) + "=" + to_string(v));
        };
    });
}

} // namespace hy::test
