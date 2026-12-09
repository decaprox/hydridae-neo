// Session state: clients, the edit lock, undo/redo, the open graph of every client, the document,
// subscriptions (04-protocol-server §4-8; rust:crates/hy-server/src/hub.rs). No sockets: a client
// is a sink for ServerMsg. Every method runs on the engine (scheduler) thread: the caller gets
// there through EngineHandle::call.
#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "hy/engine/engine.hpp"
#include "hy/hub/lsp_host.hpp"
#include "hy/protocol/messages.hpp"

namespace hy::hub {

struct HubConfig
{
    /// Patch files are read and written only below this directory.
    std::filesystem::path root;
    std::string engine_version;
    /// Viewers may operate widgets (buttons, sliders) without the edit lock.
    bool viewers_control = false;
    /// Language servers for the editors' completion (X-34); none: `LspSend` is refused.
    std::optional<LspConfig> lsp{};
    /// The engine's own settings (X-35): `get` says them and what runs, `set` checks and saves
    /// new ones. None: `GetEngineSettings` and `SetEngineSettings` are refused.
    struct Settings
    {
        std::function<protocol::res::EngineSettings()> get;
        std::function<std::expected<protocol::res::EngineSettings, std::string>(
            const protocol::EngineSettings &)>
            set;
    };
    std::optional<Settings> settings{};
    /// Lines for the engine's log (clients that come and go; empty: none). Any thread.
    std::function<void(const std::string &)> log{};
};

/// What a running engine keeps for its next start (X-46): the document (with the edits not
/// saved), where it lives, and the values of its input widgets; `boot` tells a restart of the
/// service (the same boot of the machine) from a reboot.
struct SavedSession
{
    std::string boot;                // the kernel's boot id when it was written ("": unknown)
    std::optional<std::string> path; // of the document, as Save would use it
    bool dirty = false;
    std::string patch; // the document, as a patch file
    std::vector<PresetValue> widgets;
    friend bool operator==(const SavedSession &, const SavedSession &) = default;
};
std::string to_json(const SavedSession &s);
std::expected<SavedSession, std::string> parse_saved_session(std::string_view text);
/// /proc/sys/kernel/random/boot_id ("" when there is none).
std::string kernel_boot_id();
/// Writes a temporary file next to it, flushes it to the disk, renames it over `path` (a power
/// cut leaves the old file or the new one, never half of one).
bool write_file_atomically(const std::filesystem::path &path, std::string_view text);

/// Where the messages for one client go. Called on the engine thread: it must not block.
using Sink = std::function<void(protocol::ServerMsg)>;

class Hub
{
public:
    using Clock = std::chrono::steady_clock;

    Hub(HubConfig config, const Engine &engine);

    /// Re-reads the node types from the engine (after a library reload) and tells the clients.
    void refresh_types(Engine &e);
    const HubConfig &config() const noexcept { return config_; }
    /// The language servers (X-34); null when the engine runs none.
    LspHost *lsp() noexcept { return lsp_.get(); }
    /// Sets the current document path (relative to root), e.g. after `hyd serve patch.hyp`.
    void set_path(std::optional<std::string> path) { path_ = std::move(path); }
    /// The session to keep (X-46); engine thread.
    SavedSession save_session(Engine &e, std::string boot) const;
    /// Starts from a kept session: a document with unsaved edits from its copy, a saved one from
    /// its file again (it may have changed since); the widgets' values only shown (Engine::
    /// ui_restore), and only when `widgets`. An error: nothing changed. Before the clients come.
    std::expected<std::vector<std::string>, std::string> resume(Engine &e, const SavedSession &s,
                                                                bool widgets);

    /// The document's top-level graph.
    protocol::Snapshot snapshot(Engine &e) const;
    /// Sends every client a diff of what changed in the graph they are looking at.
    void publish(Engine &e);

    void join(Engine &e, std::uint64_t id, protocol::Hello hello, Sink sink);
    void leave(Engine &e, std::uint64_t id);
    void handle(Engine &e, std::uint64_t client, protocol::ClientMsg msg);

    /// Sends pending subscription values (rate limited), widget states and buffered log lines.
    void flush(Engine &e) { flush(e, Clock::now()); }
    void flush(Engine &e, Clock::time_point now);
    /// Engine events (logs, node errors) -> clients.
    void on_events(std::vector<EngineEvent> events);

    std::size_t client_count() const noexcept { return clients_.size(); }

private:
    struct Sub
    {
        TapId tap;
        std::chrono::nanoseconds min_interval{};
        std::optional<Clock::time_point> last_sent;
        std::optional<Value> pending;
    };
    struct Client
    {
        std::string name;
        protocol::Role role = protocol::Role::Viewer;
        Sink sink;
        std::map<protocol::SubId, Sub> subs;
        /// The subpatches this client has open, outermost first (ids as clients see them).
        std::vector<NodeId> scope;
        /// What this client has been told (diffs are made against it).
        protocol::Snapshot last;
        /// X-41 (`Options`): strip charts as `UiSeries`; widget arrays as f32.
        bool series = false;
        bool f32 = false;
    };

    // snapshots
    protocol::DocInfo doc_info(const Engine &e) const;
    static protocol::NodeView node_view(const Engine &e, const NodeDef &n, NodeId id);
    static const NodeDef *def_at(const Engine &e, NodeId id);
    static const Graph *graph_in(const Engine &e, const std::vector<NodeId> &scope);
    const Graph *scoped_graph(const Engine &e) const { return graph_in(e, scope_); }
    static std::size_t valid_depth(const Engine &e, const std::vector<NodeId> &scope);
    std::expected<NodeId, std::string> local(const Engine &e, NodeId id) const;
    std::expected<std::vector<NodeId>, std::string> locals(const Engine &e,
                                                           const std::vector<NodeId> &ids) const;
    std::expected<PortRef, std::string> local_port(const Engine &e, PortRef p) const;
    NodeId visible(const Engine &e, NodeId local) const;
    protocol::Snapshot snapshot_in(const Engine &e, const std::vector<NodeId> &scope) const;
    void publish_snapshot(Engine &e);
    void push_snapshot(Engine &e, std::uint64_t client);
    void broadcast(const protocol::ServerMsg &msg) const;
    /// The widget states marked since the last frame, to every client as it takes them.
    void flush_ui(Engine &e);
    void send(std::uint64_t client, protocol::ServerMsg msg) const;
    void broadcast_lock() const;

    // requests
    void subscribe(Engine &e, std::uint64_t client, protocol::SubId sub, PortRef outlet,
                   float rate);
    void node_status(NodeId node, std::optional<std::string> error);
    template <class R, class F>
    std::expected<R, std::string> edit(Engine &e, F &&f);
    void report(std::vector<std::string> problems);
    std::expected<protocol::Response, std::string> request(Engine &e, std::uint64_t client,
                                                           protocol::Request req);
    std::expected<protocol::Response, std::string> request_in_scope(Engine &e, std::uint64_t client,
                                                                    protocol::Request req);
    std::expected<std::string, std::string> copy(const Engine &e, const std::vector<NodeId> &nodes);
    std::expected<protocol::Response, std::string> undo_redo(Engine &e, bool undo);
    void reset_document(Engine &e, std::optional<std::string> path);
    std::expected<std::filesystem::path, std::string> resolve(const std::string &rel) const;
    std::expected<protocol::Response, std::string> read_patch(const std::string &path) const;
    std::expected<protocol::Response, std::string> read_file(const std::string &path) const;
    std::expected<protocol::Response, std::string> make_dir(const std::string &path) const;
    std::expected<protocol::Response, std::string> write_file(const std::string &path,
                                                              const std::vector<std::uint8_t> &data,
                                                              bool overwrite) const;
    std::expected<protocol::Response, std::string> list_dir(const std::string &dir) const;
    std::expected<protocol::Response, std::string> list_places() const;
    std::expected<protocol::Response, std::string> list_files(const std::string &dir) const;

    HubConfig config_;
    std::uint64_t session_ = 0;
    std::vector<NodeDoc> node_types_;
    std::map<std::uint64_t, Client> clients_;
    std::unique_ptr<LspHost> lsp_; // X-34
    std::set<NodeId> keep_args_;   // X-36: nodes `edit` does not make again for new arguments
    std::optional<std::uint64_t> editor_;
    std::uint64_t revision_ = 0;
    std::vector<Graph> undo_, redo_;
    /// The scope of the client whose request is being handled (a working copy of theirs).
    std::vector<NodeId> scope_;
    std::optional<std::string> path_;
    bool dirty_ = false;
    std::map<TapId, std::pair<std::uint64_t, protocol::SubId>> taps_;
    std::vector<protocol::ServerMsg> logs_;
    std::size_t dropped_logs_ = 0;
    std::optional<Clock::time_point> last_ui_flush_;
};

} // namespace hy::hub
