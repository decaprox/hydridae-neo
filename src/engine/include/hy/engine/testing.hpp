// The test harness (03-engine §15): a virtual-clock engine with probes on outlets. Every node test
// is ported onto this.
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "hy/engine/engine.hpp"

namespace hy::testing {

/// Values that arrived at a probe. Thread-safe (a real-time engine fills it from its own thread).
class Probe
{
public:
    struct State; // opaque
    Probe();
    std::vector<Value> values() const;
    /// Arrival times in milliseconds of logical time.
    std::vector<double> times_ms() const;
    /// Returns and clears.
    std::vector<Value> take() const;
    std::size_t len() const;
    bool is_empty() const { return len() == 0; }

private:
    friend class Harness;
    friend Probe probe(Engine &, NodeId, int);
    std::shared_ptr<State> s_;
};

/// A virtual-clock engine for tests.
class Harness
{
public:
    explicit Harness(Registry registry);
    Engine engine;

    /// Adds a node from box text. Throws std::runtime_error on a parse error; an unknown type
    /// becomes a stub.
    NodeId add(std::string_view box);
    /// Throws std::runtime_error when the connection is not possible.
    void connect(NodeId from, int outlet, NodeId to, int inlet);
    /// A `__probe` node (policy Any, one Any inlet) wired to the outlet. Its label in the journal
    /// is "<node>:<outlet>".
    Probe probe(NodeId node, int outlet);
    Probe probe_labeled(NodeId node, int outlet, std::string_view label);
    void send(NodeId node, int inlet, Value value);
    void bang(NodeId node) { send(node, 0, Value::bang()); }
    void advance_ms(std::uint64_t ms);
    /// Every probe arrival in order as (label, value); clears the journal.
    std::vector<std::pair<std::string, Value>> journal();
    /// Log lines posted by nodes since the last call.
    std::vector<std::string> logs();
    std::vector<EngineEvent> events();
    std::optional<std::string> error(NodeId node) const;

private:
    struct Journal;
    std::shared_ptr<Journal> journal_;
};

/// A probe on an outlet of any engine (a real-time one for IO tests).
Probe probe(Engine &engine, NodeId node, int outlet);

/// Runs a real-time engine until `done()` is true or `timeout` passes (`done` is called from a
/// helper thread: it must be thread-safe). Returns the engine events seen meanwhile.
std::vector<EngineEvent> run_until(Engine &engine, std::chrono::milliseconds timeout,
                                   std::function<bool()> done);

/// Like run_until, but `done` runs on the calling thread between 10 ms slices of the engine, so
/// it may look at the engine itself (node_status, node_error) without a data race.
std::vector<EngineEvent> wait_for(Engine &engine, std::chrono::milliseconds timeout,
                                  const std::function<bool()> &done);

} // namespace hy::testing
