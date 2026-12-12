// The client side of the protocol: a mirror of the engine state fed by messages, and the abstract
// transport under it (04-protocol-server §9; rust:crates/hy-editor/src/session.rs). No GUI, no
// sockets: the transport is plugged in (QWebSocket in client_qt, a Hub in the tests).
#pragma once

#include <chrono>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "hy/protocol/messages.hpp"

namespace hy::client {

/// What a transport hands to the session.
struct NetClosed
{
    std::string reason;
};
using NetEvent = std::variant<protocol::ServerMsg, NetClosed>;

class Transport
{
public:
    virtual ~Transport() = default;
    virtual void send(protocol::ClientMsg msg) = 0;
    /// The next received event, or nullopt when there is none right now.
    virtual std::optional<NetEvent> poll() = 0;
};

/// What to do with the reply to a request.
struct Pending
{
    enum class Kind {
        Plain,
        Select,    // select the created/pasted nodes
        Clipboard, // put the copied fragment on the system clipboard
        Duplicate, // paste the copied fragment right away, shifted
        Files,
        OnPanel,     // select the created widget and put it on the front panel (`size`)
        NoteOnPanel, // the same at `pos`, and tell the editor to open the note for writing
        Lsp,         // LspSend: an error means the engine runs no language server
        Settings,    // Get/SetEngineSettings: an error goes to `engine_settings_error`
        FileRead,    // ReadFile of `path`: the answer or the error goes to `file_reads`
        FileWrite,   // WriteFile of `path`: done or the error goes to `file_writes`
        DirMake,     // MakeDir of `path`: done or the error goes to `dir_makes`
    };
    Kind kind = Kind::Plain;
    std::array<float, 2> size{};
    std::array<float, 2> pos{}; // NoteOnPanel
    /// Select: connect this outlet to inlet 0 of the new node once it is there and has an inlet
    /// (autopatch, as in Pd).
    std::optional<PortRef> connect_from{};
    /// Select: also connect outlet 0 of the new node to this inlet, and take this connection out
    /// once the new node is wired in its place (an object put into a wire).
    std::optional<PortRef> connect_to{};
    std::optional<std::pair<PortRef, PortRef>> unwire{};
    std::string path{}; // FileRead, FileWrite, DirMake
    friend bool operator==(const Pending &, const Pending &) = default;
};

struct LogLine
{
    std::optional<NodeId> node;
    std::string text;
    bool error = false;
};

/// X-41: a strip chart's state after a `UiSeries` change: `held` (the state as `UiStates` has
/// it, a list of `[x, y]` arrays; null: none) with the new points, or the reset ones.
Value apply_series(const Value *held, protocol::SeriesUpdate u);

class Session
{
public:
    using Clock = std::chrono::steady_clock;

    Session(Transport &transport, std::string address)
        : addr(std::move(address))
        , transport_(&transport)
    {}

    // state, read by the UI
    std::string addr;
    bool welcomed = false;
    /// X-46: the connection was lost and another is being made. Meanwhile nothing is sent (an
    /// edit or a widget would be lost or come late), the role is Viewer, and what was received
    /// stays on the screen. `lost` begins it, `reattach` hands over the new transport; the next
    /// Welcome ends it.
    bool reconnecting = false;
    /// The engine refused us (a token, a version): connecting again would not help.
    bool rejected = false;
    void lost();
    void reattach(Transport &transport);
    /// The engine's session of the last Welcome (it changes when the engine starts again), and
    /// how many times a Welcome came from another one than the one before (a restart).
    std::uint64_t engine_session = 0;
    int engine_restarts = 0;
    std::string engine_version;
    protocol::Snapshot snapshot;
    std::vector<NodeDoc> node_types;
    protocol::Role role = protocol::Role::Viewer;
    std::optional<std::string> editor;
    std::deque<LogLine> logs;
    /// A line of the client's own in the log (the connection, presets), after the engine's.
    void note(std::string text, bool error = false) { log(std::nullopt, std::move(text), error); }
    std::map<PortRef, Value> values;
    /// The last error from a request, with its time (a transient status line).
    std::optional<std::pair<std::string, Clock::time_point>> status;
    std::optional<std::pair<std::string, std::vector<protocol::FileEntry>>> files;
    /// Every listing received, by directory (a browser with several folders open at once).
    std::map<std::string, std::vector<protocol::FileEntry>, std::less<>> listings;
    /// Directory listings with sizes and times (X-32), by directory; `ask_dir` asks for one (to
    /// an engine that does not know the request it asks `ListFiles`, which lands in `listings`).
    std::map<std::string, std::vector<protocol::res::DirEntry>, std::less<>> dirs;
    void ask_dir(const std::string &dir);
    /// The root of the engine and its places (X-33), once asked with `ask_places`.
    std::optional<protocol::res::Places> places;
    void ask_places();
    /// The language server on the engine's machine (X-34): `lsp_send` passes a message on (only
    /// to an engine of this repository); what the server says lands in `lsp_in`; `lsp_refused`
    /// once the engine has said it runs none (the editor then uses one of its own).
    void lsp_send(std::string body);
    std::deque<std::string> lsp_in;
    bool lsp_refused = false;
    /// The engine's own settings and what it runs with (X-35): `ask_engine_settings` asks,
    /// `set_engine_settings` changes them (editor only); the answer lands in `engine_settings`,
    /// a refusal in `engine_settings_error`. An engine without them never answers.
    void ask_engine_settings();
    /// A value to an inlet that stands for an argument, and the box text with it written (X-36):
    /// to an engine of this repository one `SendAndSet`; to another only the value.
    void send_and_set(PortRef to, Value value, std::string text);
    /// All the data of a widget (X-37, a chart's series): the answer lands in `exports` (only
    /// to an engine of this repository; false when it is not one).
    bool ask_export(NodeId node);
    std::map<NodeId, protocol::res::NodeData> exports;
    /// A file of the engine's machine (X-48, editor only, to an engine of this repository;
    /// false when it is not one): its bytes, or why not, land in `file_reads[path]`.
    bool read_file(const std::string &path);
    std::map<std::string, std::variant<std::vector<std::uint8_t>, std::string>> file_reads;
    /// Writes a file there (X-48): `file_writes[path]` gets "" when done, else why not (starting
    /// with "exists:" when it is there and `overwrite` is false).
    bool write_file(const std::string &path, std::vector<std::uint8_t> data, bool overwrite);
    std::map<std::string, std::string> file_writes;
    /// Makes a folder there: `dir_makes[path]` gets "" when done, else why not (starting with
    /// "exists:" when it is there); false against an engine that cannot.
    bool make_dir(const std::string &path);
    std::map<std::string, std::string> dir_makes;
    void set_engine_settings(const protocol::EngineSettings &s);
    std::optional<protocol::res::EngineSettings> engine_settings;
    std::optional<std::string> engine_settings_error;
    /// The document's presets (X-43): `ask_presets` lists them, `store_preset` and
    /// `delete_preset` (editor) change them; each answers the names into `presets`.
    /// `recall_preset` sets the widgets (editor, viewers with --viewers-control). Against an
    /// engine without them: nothing is sent.
    void ask_presets();
    void store_preset(std::string name);
    void recall_preset(std::string name);
    void delete_preset(std::string name);
    std::optional<std::vector<std::string>> presets;
    /// How many times this client moved a widget (`widget_input`): the editor tells by it that the
    /// widgets no longer are as a preset set them.
    std::uint64_t widget_inputs = 0;
    /// Nodes the UI should select (after create/paste).
    std::optional<std::vector<NodeId>> select;
    /// A note the user created on the panel: the panel opens it for writing (consumed there).
    std::optional<NodeId> new_note;
    /// Text the UI should put on the clipboard: the last fragment copied; `clipboard_serial` grows
    /// with each, so the UI puts each one on the system clipboard once.
    std::optional<std::string> clipboard;
    std::uint64_t clipboard_serial = 0;
    /// Widget states from the engine.
    std::map<NodeId, Value> ui_states;
    bool viewers_control = false;
    /// Panel placements sent to the engine and not yet confirmed (a second widget added right
    /// away must not get the same spot).
    std::map<NodeId, PanelPlacement> reserved_panel;

    bool can_edit() const noexcept { return role == protocol::Role::Editor; }
    /// Whether this client may operate widgets.
    bool can_operate() const noexcept { return can_edit() || viewers_control; }

    /// How long a locally entered widget value wins over the engine state.
    static constexpr std::chrono::milliseconds local_hold{400};
    /// The value the user just entered while it is younger than `local_hold`, else the engine's.
    const Value *widget_state(NodeId id, Clock::time_point now = Clock::now()) const;
    /// Seconds since the engine state of a widget last changed (a huge number if never).
    float widget_changed_ago(NodeId id, Clock::time_point now = Clock::now()) const;
    void widget_input(NodeId node, Value value, Clock::time_point now = Clock::now());

    /// Grows with everything that may change what the UI shows (a message from the engine, a value
    /// entered locally): a view that sees the same number need not repaint for the session's sake.
    std::uint64_t revision() const noexcept { return revision_; }
    /// Like `revision`, but not grown by widget states and outlet values alone (`UiStates`,
    /// `Values`): a view whose structure revision is the same only repaints the widgets in
    /// `take_changed_widgets`.
    std::uint64_t structure_revision() const noexcept { return structure_revision_; }
    /// The widgets whose engine state changed since the last call.
    std::set<NodeId> take_changed_widgets() { return std::exchange(changed_widgets_, {}); }
    /// Whether a locally entered value is still shown instead of the engine's (it will expire).
    bool echo_pending(Clock::time_point now = Clock::now()) const;

    /// Whether the engine knows `SetPanels` (X-27): the engines of this repository do, the Rust one
    /// does not and would drop the connection at the unknown request. They are told apart by the
    /// nodes they offer: only ours has `note` (X-18).
    bool supports_panel_batch() const noexcept;
    /// Places or removes several nodes on the panel: one `SetPanels` (one step of undo) when the
    /// engine knows it, else one `SetPanel` each. Nothing is sent for an empty list.
    void set_panels(std::vector<std::pair<NodeId, std::optional<PanelPlacement>>> items);

    /// What the parameters of node types can be (X-30), by type, as the engine last answered.
    std::map<std::string, std::vector<ParamChoices>, std::less<>> choices;
    /// Asks the engine for the choices of `type` (an answer lands in `choices`); nothing is sent
    /// to an engine that does not know the request (Rust).
    void ask_choices(const std::string &type);
    /// The text of patch files the engine sent (X-31), by path; for the previews of the file
    /// dialogs. `ask_patch` asks for one (nothing is sent to an engine that does not know it).
    std::map<std::string, std::string, std::less<>> patch_texts;
    void ask_patch(const std::string &path);

    /// Puts a widget on the front panel, below everything that is there.
    void place_on_panel(NodeId node, std::array<float, 2> size);
    PanelPlacement next_free_spot(std::array<float, 2> size) const;

    /// Sends a request. A move, a new size (`SetAttr size`) or a place on the panel shows in
    /// `snapshot` at once and stays there until the engine answers (an answer of the engine for
    /// an older request does not take it back); a refusal brings the engine's back.
    void request(protocol::Request req, Pending pending);
    void req(protocol::Request r) { request(std::move(r), Pending{}); }

    /// Processes everything received. Returns the reason if the connection closed (or the engine
    /// rejected us).
    std::optional<std::string> poll(Clock::time_point now = Clock::now());

    /// Declarative subscriptions: makes the set of observed outlets equal to `want`.
    void want_values(const std::vector<PortRef> &want);

    const NodeDoc *doc_for(const std::string &type) const;

private:
    static constexpr std::size_t max_log_lines = 1000;
    static constexpr float sub_rate_hz = 15.0f;

    void log(std::optional<NodeId> node, std::string text, bool error);
    std::optional<std::string> on_msg(protocol::ServerMsg m, Clock::time_point now);
    void on_reply(protocol::ReqId id, protocol::Response result, Clock::time_point now);

    /// What a request in flight changed locally in one node (only the fields it sets).
    struct Local
    {
        NodeId node;
        std::optional<std::array<float, 2>> pos{};
        bool size_set = false;       // `size` is meant (nullopt: no attribute)
        std::optional<Value> size{}; // attrs["size"]
        bool panel_set = false;      // `panel` is meant (nullopt: off the panel)
        std::optional<PanelPlacement> panel{};
        friend bool operator==(const Local &, const Local &) = default;
    };
    static std::vector<Local> locals_of(const protocol::Request &r);
    void apply_local(const Local &l);
    void reapply_locals();
    std::map<protocol::ReqId, std::vector<Local>> local_;        // in flight, by request
    std::map<protocol::ReqId, std::vector<Local>> local_before_; // the engine's, to restore

    std::uint64_t revision_ = 0;
    /// A new node to wire once it arrives: from an outlet to its inlet 0, from its outlet 0 to an
    /// inlet, and a connection it replaces.
    struct Wiring
    {
        std::optional<PortRef> from;
        NodeId node;
        std::optional<PortRef> to;
        std::optional<std::pair<PortRef, PortRef>> unwire;
    };
    std::optional<Wiring> autopatch_;
    std::uint64_t structure_revision_ = 0;
    std::set<NodeId> changed_widgets_;
    Transport *transport_;
    std::map<PortRef, protocol::SubId> subs_;
    std::map<protocol::SubId, PortRef> sub_ports_;
    protocol::SubId next_sub_ = 0;
    protocol::ReqId next_req_ = 0;
    std::map<protocol::ReqId, Pending> pending_;
    /// Values the user just entered, shown until the engine's echo arrives (hides latency).
    std::map<NodeId, std::pair<Value, Clock::time_point>> ui_local_;
    std::map<NodeId, Clock::time_point> ui_changed_at_;
};

} // namespace hy::client
