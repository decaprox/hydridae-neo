#include "hy/engine/testing.hpp"

#include <atomic>
#include <stdexcept>
#include <thread>

namespace hy::testing {

struct Probe::State
{
    mutable std::mutex m;
    std::vector<std::pair<Time, Value>> values;
};

Probe::Probe()
    : s_(std::make_shared<State>())
{}

std::vector<Value> Probe::values() const
{
    std::lock_guard lock(s_->m);
    std::vector<Value> v;
    for (const auto &[t, x] : s_->values)
        v.push_back(x);
    return v;
}

std::vector<double> Probe::times_ms() const
{
    std::lock_guard lock(s_->m);
    std::vector<double> v;
    for (const auto &[t, x] : s_->values)
        v.push_back(t.as_millis_f64());
    return v;
}

std::vector<Value> Probe::take() const
{
    std::lock_guard lock(s_->m);
    std::vector<Value> v;
    for (auto &[t, x] : s_->values)
        v.push_back(std::move(x));
    s_->values.clear();
    return v;
}

std::size_t Probe::len() const
{
    std::lock_guard lock(s_->m);
    return s_->values.size();
}

struct Harness::Journal
{
    std::mutex m;
    std::vector<std::pair<std::string, Value>> entries;
};

namespace {

class ProbeNode final : public Node
{
public:
    ProbeNode(std::string label, std::shared_ptr<Probe::State> values,
              std::function<void(const std::string &, const Value &)> journal)
        : label_(std::move(label))
        , values_(std::move(values))
        , journal_(std::move(journal))
    {}
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        {
            std::lock_guard lock(values_->m);
            values_->values.emplace_back(ctx.now(), v);
        }
        if (journal_)
            journal_(label_, v);
    }

private:
    std::string label_;
    std::shared_ptr<Probe::State> values_;
    std::function<void(const std::string &, const Value &)> journal_;
};

} // namespace

Harness::Harness(Registry registry)
    : engine(std::move(registry), ClockMode::Virtual)
    , journal_(std::make_shared<Journal>())
{}

NodeId Harness::add(std::string_view box)
{
    auto id = engine.add_node_text(box);
    if (!id)
        throw std::runtime_error("cannot add `" + std::string(box) + "`: " + id.error().message);
    return *id;
}

void Harness::connect(NodeId from, int outlet, NodeId to, int inlet)
{
    const auto r = engine.connect(PortRef{from, static_cast<std::uint16_t>(outlet)},
                                  PortRef{to, static_cast<std::uint16_t>(inlet)});
    if (!r)
        throw std::runtime_error("cannot connect #" + std::to_string(from.v) + ":" +
                                 std::to_string(outlet) + " \xe2\x86\x92 #" + std::to_string(to.v) +
                                 ":" + std::to_string(inlet) + ": " + r.error().message);
}

Probe Harness::probe(NodeId node, int outlet)
{
    return probe_labeled(node, outlet, std::to_string(node.v) + ":" + std::to_string(outlet));
}

Probe Harness::probe_labeled(NodeId node, int outlet, std::string_view label)
{
    Probe p;
    auto journal = journal_;
    auto inst =
        Instance::make<ProbeNode>(Ports().hot("in", PortType::Any), std::string(label), p.s_,
                                  [journal](const std::string &l, const Value &v) {
                                      std::lock_guard lock(journal->m);
                                      journal->entries.emplace_back(l, v);
                                  })
            .with_policy(Policy::Any);
    const NodeId id = engine.add_instance(NodeDef("__probe"), std::move(inst));
    connect(node, outlet, id, 0);
    return p;
}

void Harness::send(NodeId node, int inlet, Value value)
{
    engine.send(PortRef{node, static_cast<std::uint16_t>(inlet)}, std::move(value));
}

void Harness::advance_ms(std::uint64_t ms)
{
    engine.advance(std::chrono::milliseconds(ms));
}

std::vector<std::pair<std::string, Value>> Harness::journal()
{
    std::lock_guard lock(journal_->m);
    return std::exchange(journal_->entries, {});
}

std::vector<EngineEvent> Harness::events()
{
    return engine.drain_events();
}

std::vector<std::string> Harness::logs()
{
    std::vector<std::string> lines;
    for (EngineEvent &e : events())
        if (e.kind == EngineEvent::Kind::Log)
            lines.push_back(std::move(e.text));
    return lines;
}

std::optional<std::string> Harness::error(NodeId node) const
{
    const std::string *e = engine.node_error(node);
    return e ? std::optional(*e) : std::nullopt;
}

Probe probe(Engine &engine, NodeId node, int outlet)
{
    Probe p;
    auto inst =
        Instance::make<ProbeNode>(Ports().hot("in", PortType::Any),
                                  std::to_string(node.v) + ":" + std::to_string(outlet), p.s_,
                                  std::function<void(const std::string &, const Value &)>{})
            .with_policy(Policy::Any);
    const NodeId id = engine.add_instance(NodeDef("__probe"), std::move(inst));
    const auto r =
        engine.connect(PortRef{node, static_cast<std::uint16_t>(outlet)}, PortRef{id, 0});
    if (!r)
        throw std::runtime_error("cannot probe #" + std::to_string(node.v) + ":" +
                                 std::to_string(outlet) + ": " + r.error().message);
    return p;
}

std::vector<EngineEvent> run_until(Engine &engine, std::chrono::milliseconds timeout,
                                   std::function<bool()> done)
{
    std::atomic<bool> stop{false};
    std::thread watcher([&] {
        const auto t0 = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - t0 < timeout && !done())
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        stop = true;
        engine.handle().call([](Engine &) {}); // wake the loop
    });
    std::vector<EngineEvent> events;
    engine.run_realtime(stop, [&events](std::vector<EngineEvent> batch) {
        for (EngineEvent &e : batch)
            events.push_back(std::move(e));
    });
    watcher.join();
    return events;
}

std::vector<EngineEvent> wait_for(Engine &engine, std::chrono::milliseconds timeout,
                                  const std::function<bool()> &done)
{
    std::vector<EngineEvent> events;
    const auto t0 = std::chrono::steady_clock::now();
    while (!done() && std::chrono::steady_clock::now() - t0 < timeout)
        for (EngineEvent &e :
             run_until(engine, std::chrono::milliseconds(10), [] { return false; }))
            events.push_back(std::move(e));
    return events;
}

} // namespace hy::testing
