// The engine: slots, routes, the cascade (03-engine §5) and the run loops on top of Scheduler.
//
// Scheduler thread only (T1). What is not here yet: the inbox, EngineHandle and NodeSender
// (M2-04); load(Patch), live edits (M2-05); subpatches and clone (M2-06); buses are delivered
// here, their library side comes with M2-07.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

#include "hy/core/patch.hpp"
#include "hy/core/subpatch.hpp"
#include "hy/core/text.hpp"
#include "hy/engine/ctx.hpp"
#include "hy/engine/id_map.hpp"
#include "hy/engine/inbox.hpp"
#include "hy/engine/io.hpp"
#include "hy/engine/metrics.hpp"
#include "hy/engine/node.hpp"
#include "hy/engine/sched.hpp"

namespace hy {

struct Limits
{
    /// Deliveries per cascade before it is aborted (feedback-loop protection).
    std::uint64_t max_deliveries = 100'000;
    /// Pending deliveries on the cascade stack before it is aborted.
    std::size_t max_stack = 10'000;
    /// Real-time mode: spin and idle limits.
    RunLimits run;
};

struct EngineError
{
    enum class Kind { NoNode, NoOutlet, NoInlet, Graph, Text };
    Kind kind = Kind::NoNode;
    std::string message; // "no node #N", "node #N has no outlet P", …
    friend bool operator==(const EngineError &, const EngineError &) = default;
};

/// Observer of an outlet (client subscriptions): only the latest value is kept.
struct TapId
{
    std::uint64_t v = 0;
    friend auto operator<=>(const TapId &, const TapId &) = default;
};

/// Problems found while loading a patch or applying a graph. The patch still loads.
struct LoadReport
{
    std::vector<std::string> problems;
    friend bool operator==(const LoadReport &, const LoadReport &) = default;
};

/// Engine id of the first hidden node (inside subpatches). Ids of the document stay below.
inline constexpr std::uint32_t hidden_base = 0x8000'0000;
inline bool is_hidden(NodeId id) noexcept
{
    return id.v >= hidden_base;
}

class Engine final : public LoopHost
{
public:
    explicit Engine(Registry registry, ClockMode clock = ClockMode::Virtual);
    ~Engine() override;
    Engine(const Engine &) = delete;
    Engine &operator=(const Engine &) = delete;

    void set_limits(const Limits &l) { limits_ = l; }
    const Limits &limits() const noexcept { return limits_; }

    /// Enables Ctx::spawn. Not owned: the runtime must outlive the engine's use of it (T6: the
    /// engine stops first, then the runtime).
    void set_runtime(IoRuntime *rt) noexcept { io_.runtime = rt; }
    /// Thread-safe entry points; they fail (return false) once the engine is destroyed.
    EngineHandle handle() const { return EngineHandle(inbox_); }

    Registry &registry() noexcept { return registry_; }
    const Patch &patch() const noexcept { return patch_; }
    Time now() const noexcept { return sched_.now(); }
    const Metrics &metrics() const noexcept { return metrics_; }

    // Per node ----------------------------------------------------------------------------
    const Ports *ports(NodeId id) const;
    std::optional<Policy> policy(NodeId id) const;
    const std::string *node_error(NodeId id) const;
    const std::string *node_status(NodeId id) const;

    // Loading and live editing (between cascades) -----------------------------------------
    /// Stops every node, clears buses and variables, installs the patch and starts it. Unknown
    /// types and failing factories become stubs; connections to missing ports are dropped. Problems
    /// are reported as `#N: problem` and `dropped connection #A:p → #B:q (no such port)`.
    LoadReport load(Patch patch);
    /// Replaces the arguments and recreates the instance. Returns the connections that no longer
    /// fit its ports (they are dropped).
    std::expected<std::vector<Connection>, EngineError> set_args(NodeId id,
                                                                 std::vector<Value> args);
    /// `@policy` is applied directly; anything else goes to Node::on_attr, and the node is
    /// recreated if it does not handle the change in place. Returns dropped connections.
    std::expected<std::vector<Connection>, EngineError> set_attr(NodeId id, std::string_view name,
                                                                 Value value);
    std::expected<void, EngineError> move_node(NodeId id, std::array<float, 2> pos);
    /// Brings the running patch to `target` with the fewest changes: removed nodes stop, new ones
    /// start, nodes whose type/args/sub changed are recreated, nodes whose attrs changed are
    /// offered the change (on_attr) and recreated if they refuse; untouched nodes keep their
    /// state. This is what undo/redo, paste and every client edit stand on. Returns problems.
    std::vector<std::string> apply_graph(const Graph &target);
    /// The same, but a node of `keep` whose arguments alone changed is not made again: its new
    /// arguments are only written to the patch (the running node already got the value).
    std::vector<std::string> apply_graph(const Graph &target, const std::set<NodeId> &keep);
    /// Replaces document metadata without touching nodes.
    void set_meta(PatchMeta meta, std::optional<PanelSettings> panel);

    // Widgets (03 §9) ---------------------------------------------------------------------
    const std::string *widget(NodeId id) const;
    /// A widget, or a node with Instance::ui: WidgetInput may reach it.
    bool takes_ui(NodeId id) const;
    /// Node::on_ui as a new cascade.
    void ui_input(NodeId id, Value value);
    /// Node::on_ui with whatever it sends dropped: the widget shows the value, nothing follows
    /// (a resumed session, X-46).
    void ui_restore(NodeId id, Value value);
    std::optional<Value> ui_state(NodeId id);
    /// Node::export_data (X-37).
    std::optional<Value> export_data(NodeId id);
    /// The wall-clock time of logical time 0.
    Timestamp wall_base() const noexcept { return sched_.wall_base(); }
    /// States of the widgets marked by Ctx::ui_changed (or just installed) since the last call.
    std::vector<std::pair<NodeId, Value>> take_ui_updates();
    /// X-41: take_ui_updates for clients of two kinds. For every marked node: its series frame
    /// when `series` (Node::ui_series), and its state when `states` or it gave no frame.
    struct UiUpdate
    {
        NodeId id;
        std::optional<Value> state;
        std::optional<SeriesFrame> series;
    };
    std::vector<UiUpdate> take_ui_frame(bool states, bool series);
    /// States of every widget node (for a newly connected client).
    std::vector<std::pair<NodeId, Value>> all_ui_states();

    // Presets (X-43) ----------------------------------------------------------------------
    /// Whether a widget kind is an input whose state a preset keeps (toggle, valve, number,
    /// slider, knob, textedit, menu, radio).
    static bool is_preset_widget(std::string_view kind) noexcept;
    /// The state of every such widget of the document (in subpatches too, first copies), by path.
    std::vector<PresetValue> preset_values();
    /// Node::on_ui of every widget of the preset that is still there and still of a preset kind,
    /// in path order, each a cascade; returns how many got their value. `emit` false: ui_restore
    /// instead (shown, not sent on).
    std::size_t recall(const Preset &preset, bool emit = true);
    /// The document's presets (written with the patch).
    const std::vector<Preset> &presets() const noexcept { return patch_.presets; }
    void set_presets(std::vector<Preset> presets) { patch_.presets = std::move(presets); }

    // Building ----------------------------------------------------------------------------
    /// Adds a node; an unknown type or a failing factory gives a stub and a NodeError event.
    NodeId add_node(NodeDef def);
    /// From box text, e.g. `metro 100 @autostart`.
    std::expected<NodeId, EngineError> add_node_text(std::string_view text,
                                                     std::array<float, 2> pos = {});
    /// With an instance made by the caller (probes, tests).
    NodeId add_instance(NodeDef def, Instance instance);
    std::expected<NodeDef, EngineError> remove_node(NodeId id);
    std::expected<void, EngineError> connect(PortRef from, PortRef to);
    std::expected<void, EngineError> disconnect(PortRef from, PortRef to);
    std::expected<void, EngineError> reorder(PortRef from, PortRef to, std::size_t index);
    /// Both nodes exist and have the outlet / inlet.
    std::expected<void, EngineError> check_ports(PortRef from, PortRef to) const;
    /// Puts a new instance into the slot of an existing node: new generation (timers and async
    /// messages of the old one are dropped), buses unlistened, tasks cancelled, on_stop of the old
    /// one, on_start of the new one. False if there is no such node.
    bool replace_instance(NodeId id, Instance instance);

    /// Reinstalls every node (hidden ones too) that matches `pred`, e.g. after its type was
    /// reloaded. Returns their ids.
    std::vector<NodeId> recreate_nodes(const std::function<bool(const NodeDef &)> &pred);

    // Scopes, for editors (03 §10.3) --------------------------------------------------------
    /// Ids of the document that lead to `id`: `[id]` for a node of the document, `[p, inner]` for
    /// a node inside subpatch `p` (first copy). Null for a copy but the first, or an unknown node.
    std::optional<std::vector<NodeId>> local_path(NodeId id) const;
    /// The engine id of node `local` of the graph held by `owner` (first copy); no owner = the
    /// document level.
    std::optional<NodeId> visible_id(std::optional<NodeId> owner, NodeId local) const;
    /// The node that holds `id`; null for a node of the document.
    std::optional<NodeId> owner_of(NodeId id) const;

    // Taps --------------------------------------------------------------------------------
    TapId tap(PortRef outlet);
    void untap(TapId id);
    /// Latest value of every tap that saw one since the last call.
    std::vector<std::pair<TapId, Value>> take_tap_values();

    // Execution ---------------------------------------------------------------------------
    /// Delivers `value` to an inlet now, as a new cascade.
    void send(PortRef to, Value value);
    /// Schedules a delivery at logical time `at`.
    void send_at(Time at, PortRef to, Value value);
    /// Writes a line to the engine log (not tied to a node).
    void log(std::string text);
    std::vector<EngineEvent> drain_events();

    std::size_t pending_events() const noexcept { return sched_.size(); }
    std::optional<Time> next_event_time() { return sched_.peek_time(); }
    void set_wall_base(Timestamp base) noexcept { sched_.set_wall_base(base); }
    Scheduler &scheduler() noexcept { return sched_; }

    /// Virtual clock: everything up to `t` inclusive, without sleeping.
    void run_until(Time t);
    void advance(std::chrono::nanoseconds d);
    /// Real clock: until `stop`; `on_events` gets the engine events after each batch of work.
    void run_realtime(const std::atomic<bool> &stop,
                      std::function<void(std::vector<EngineEvent>)> on_events);

    // LoopHost
    void drain_inbox() override;
    void dispatch(Entry entry) override;
    bool wait_message(std::chrono::nanoseconds timeout) override;
    bool has_events() const override { return !events_.empty(); }
    void flush_events() override;

private:
    /// How a proxy hands what it receives to its inside.
    struct Links
    {
        std::vector<std::vector<NodeId>>
            inlets; // per inlet after `target`: `inlet` nodes, one per copy
        std::vector<std::vector<NodeId>> outlets; // per outlet: `outlet` nodes, one per copy
        std::size_t offset = 0; // leading inlets that belong to the proxy (1 = target)
        bool select = false;
    };
    struct Slot
    {
        std::optional<std::string> widget;
        bool ui = false; // Instance::ui
        std::unique_ptr<Node> node;
        Inputs inputs;
        Ports ports;
        Policy policy = Policy::HotCold;
        std::uint32_t generation = 0;
        std::optional<std::string> error;
        std::optional<std::string> status;
        std::vector<IoHandle> tasks;
        std::optional<Links> proxy; // set when this node holds a graph (subpatch, abstraction)
        std::string type;           // the node type it was created from ("" = not by type)
        std::optional<Value> carried_state; // from the previous instance, for load_state
        /// Per outlet: the inlets it feeds, in fan-out order (the routes of 03 §5). Kept here so
        /// that a delivery finds its node and its targets with one lookup.
        std::vector<std::vector<PortRef>> routes;
    };
    using HiddenKey = std::tuple<NodeId, std::uint32_t, NodeId>; // (owner, copy, id in the graph)
    /// Bookkeeping of hidden nodes (03 §10.1). Their ids are stable while the owner lives.
    struct Hidden
    {
        std::map<HiddenKey, NodeId> ids;
        std::unordered_map<NodeId, HiddenKey> info;
        std::map<std::pair<NodeId, std::uint32_t>, std::int64_t> instances; // `#0`
        std::unordered_map<NodeId, NodeDef> defs;
        std::map<NodeId, std::vector<NodeId>> children;
        std::map<NodeId, std::vector<Connection>> conns;
        std::uint32_t next_id = 0;
        std::int64_t next_instance = 0;
        NodeId id(NodeId owner, std::uint32_t copy, NodeId local);
        std::int64_t instance(NodeId owner, std::uint32_t copy);
    };
    /// One entry of the cascade stack: a value for an inlet, or for a node on a bus. A plain
    /// struct, not a variant: every delivery moves it twice, and a Value inside a variant inside
    /// a variant costs two visits per move.
    struct Delivery
    {
        PortRef to; // on a bus: the node (the port is unused)
        Value value;
        Symbol bus; // interned: a delivery carries a pointer, not a string
        bool on_bus = false;
    };

    std::optional<std::string> install(const NodeDef &def);
    Instance stub_for(NodeId id) const;
    /// `type` decides whether the state of the instance being replaced is carried over (X-29):
    /// only between instances of the same, non-empty type.
    void install_instance(NodeId id, Instance instance, Policy policy,
                          std::optional<std::string> error, std::string_view type = {});
    void stop_slot(Slot &slot);
    void unlisten_all(NodeId id);
    void rebuild_routes();
    void rebuild_outlet(PortRef from);
    void handle_inbox(InboxMsg msg);
    // engine_subpatch.cpp
    std::optional<std::expected<Instance, std::string>> subpatch_instance(const NodeDef &def) const;
    std::expected<Instance, std::string> clone_instance(const NodeDef &def) const;
    std::optional<std::string> expand(const NodeDef &def, const Subpatch &subpatch);
    Links links_for(NodeId owner, const Subpatch &subpatch) const;
    std::vector<std::string> reconcile(NodeId owner, std::vector<NodeDef> desired,
                                       std::vector<Connection> conns);
    void drop_node(NodeId id);
    void drop_children(NodeId owner);
    void forget(NodeId owner);
    std::optional<std::vector<PortRef>> redirect(PortRef to) const;
    static std::optional<std::vector<PortRef>> redirect(const Slot &slot, PortRef to);
    std::vector<PortRef> emission_ports(PortRef p) const;
    std::size_t depth(NodeId id) const;
    NodeId root_of(NodeId id) const;
    std::vector<NodeId> recreate_hidden(const std::function<bool(const NodeDef &)> &pred);
    std::vector<EngineEvent> propagate(std::vector<EngineEvent> events);
    std::vector<Connection> recreate(NodeId id);
    bool apply_attrs(NodeId id, const Attrs &old_attrs, const Attrs &new_attrs);
    std::vector<std::string> drop_invalid_connections();
    void start_nodes(std::span<const NodeId> ids);

    void set_error(NodeId id, std::string message);
    void set_error(NodeId id, Slot &slot, std::string message);
    /// Calls `f(node, ctx)` with the node's Ctx; what it emits is appended to `out`.
    template <class F>
    void invoke_into(NodeId id, Slot &slot, std::vector<Emit> &out, F &&f);
    template <class F>
    std::vector<Emit> invoke(NodeId id, F &&f);
    /// Moves the emitted values onto the stack (`emits` is left empty).
    void push_emits(NodeId from, Slot *src, std::vector<Emit> &emits, std::vector<Delivery> &stack);
    void deliver(PortRef to, Slot &slot, Value &&value, std::vector<Emit> &out);
    void cascade(NodeId origin, std::vector<Emit> emits);
    void cascade_from(PortRef to, Value value);
    void run_stack(std::vector<Delivery> stack);

    Registry registry_;
    std::shared_ptr<Inbox> inbox_ = std::make_shared<Inbox>();
    IoContext io_{inbox_, nullptr};
    Patch patch_;
    DenseIdMap<Slot> slots_;
    Scheduler sched_;
    std::vector<EngineEvent> events_;
    Limits limits_;
    Metrics metrics_;
    std::uint32_t next_generation_ = 0;
    std::vector<Delivery> stack_;
    std::vector<Emit> emits_; // the buffer of run_stack, kept for its capacity
    Buses buses_;
    std::unordered_map<std::string, Value> vars_;
    Hidden hidden_;
    std::vector<NodeId> pending_start_;
    std::unordered_map<PortRef, std::vector<TapId>> taps_;
    std::unordered_map<TapId, Value, std::function<std::size_t(TapId)>> tap_values_{
        0, [](TapId t) { return std::hash<std::uint64_t>{}(t.v); }};
    std::uint64_t next_tap_ = 0;
    std::set<NodeId> ui_dirty_;
    std::function<void(std::vector<EngineEvent>)> on_events_;
};

} // namespace hy
