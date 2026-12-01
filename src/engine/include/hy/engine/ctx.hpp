// Ctx: what a node may do inside a callback (03-engine §2). Valid only during the call.
//
// The engine builds a Ctx from CtxParts (references into its own state); nodes never do. The
// calls that need threads (`sender()`, `spawn()`) come with M2-04.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "hy/core/graph.hpp"
#include "hy/core/ports.hpp"
#include "hy/engine/event.hpp"
#include "hy/engine/io.hpp"
#include "hy/engine/sched.hpp"

namespace hy {

/// What a callback produced, in call order.
struct Emit
{
    enum class Kind { Out, Bus };
    Kind kind = Kind::Out;
    std::size_t outlet = 0; // Out
    std::string bus;        // Bus
    Value value;
};

/// Bus name -> listening nodes, delivered in id order.
using Buses = std::unordered_map<std::string, std::set<NodeId>>;

/// Last value and freshness of every inlet.
struct Inputs
{
    std::vector<std::optional<Value>> slots;
    std::vector<bool> fresh;

    Inputs() = default;
    explicit Inputs(std::size_t n)
        : slots(n)
        , fresh(n, false)
    {}
};

/// What the engine lends to IO: the inbox (weak: a sender never keeps the engine alive) and the
/// runtime (null = none, `spawn` fails).
struct IoContext
{
    std::weak_ptr<Inbox> inbox;
    IoRuntime *runtime = nullptr;
};

/// References into the engine's state that a Ctx works on.
struct CtxParts
{
    NodeId id;
    std::uint32_t generation = 0;
    Inputs &inputs;
    const Ports &ports;
    Policy policy = Policy::HotCold;
    std::vector<Emit> &out;
    Scheduler &sched;
    std::vector<EngineEvent> &events;
    std::optional<std::string> &error;
    std::optional<std::string> &status;
    std::set<NodeId> &ui_dirty;
    Buses &buses;
    std::unordered_map<std::string, Value> &vars;
    const IoContext *io = nullptr;
    std::vector<IoHandle> *tasks = nullptr;
};

class Ctx
{
public:
    explicit Ctx(CtxParts parts) noexcept
        : p_(parts)
    {}
    Ctx(const Ctx &) = delete;
    Ctx &operator=(const Ctx &) = delete;

    NodeId node_id() const noexcept { return p_.id; }
    /// Logical time of the current cascade.
    Time now() const noexcept { return p_.sched.now(); }
    /// wall_base + now.
    Timestamp wall_time() const noexcept { return p_.sched.wall_time(); }
    const Ports &ports() const noexcept { return p_.ports; }

    /// Last value in `inlet`; null when none has arrived (or the inlet does not exist).
    const Value *input(std::size_t inlet) const noexcept;
    std::optional<double> input_f64(std::size_t inlet) const noexcept;
    /// Stores without firing (initial values from arguments). Out of range: ignored.
    void set_input(std::size_t inlet, Value v);
    /// Stores `v`, marks the slot fresh, applies the policy; true if the node should fire.
    /// Any: always; HotCold: the inlet is hot; AllReady: every inlet is fresh (then all are reset).
    /// An inlet out of range: false.
    bool accept(std::size_t inlet, Value v);

    /// Sends from `outlet`; delivered after the callback returns, depth-first in call order.
    void emit(std::size_t outlet, Value v);
    /// To every node listening on `name`, in id order; ordered with `emit`.
    void send_bus(std::string_view name, Value v);
    /// Values sent on the bus arrive in Node::on_named. Lasts until the node is removed/recreated.
    void listen(std::string_view name);
    void unlisten(std::string_view name);

    /// A shared named variable (node `value`); lives until a new patch is loaded.
    const Value *var(std::string_view name) const;
    void set_var(std::string_view name, Value v);

    /// Node::on_timer(token) as the start of a new cascade; the past is clamped to now.
    TimerId schedule_at(Time at, std::uint64_t token);
    TimerId schedule_in(std::chrono::nanoseconds delay, std::uint64_t token);
    void cancel(TimerId timer);

    /// A line in the engine log.
    void post(std::string text);
    /// Marks the node as being in error; the same text twice in a row is reported once.
    void error(std::string message);
    /// NodeOk event if there was an error.
    void clear_error();
    /// Short status under the node; the same text is not reported again; "" clears.
    void set_status(std::string text);
    /// The widget state changed: clients get Node::ui_state on their next frame.
    void ui_changed();

    /// A handle for tasks and threads that send messages to this node (Node::on_async). Valid as
    /// long as the engine lives; it carries the node's generation.
    NodeSender sender() const;
    /// Hands `task` to the IoRuntime; it is cancelled when the node is removed or recreated.
    /// Without a runtime: error("engine has no async runtime") and false.
    bool spawn(std::unique_ptr<IoTask> task);

private:
    CtxParts p_;
};

} // namespace hy
