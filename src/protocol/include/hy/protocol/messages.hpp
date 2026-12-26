// Session protocol between the engine (`hyd`) and clients (04-protocol-server §3;
// rust:crates/hy-protocol/src/lib.rs). The order of variants and of fields is the wire format:
// DO NOT CHANGE without a new protocol version and an ADR.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "hy/core/graph.hpp"
#include "hy/core/ports.hpp"
#include "hy/core/value.hpp"

namespace hy::protocol {

/// Client and engine refuse to talk if the versions differ.
inline constexpr std::uint32_t protocol_version = 5;
/// Default TCP port of the engine's session server.
inline constexpr std::uint16_t default_port = 7477;

using ReqId = std::uint64_t;
using SubId = std::uint32_t;

/// X-35: the engine's own settings, kept by `hyd` in `$XDG_CONFIG_HOME/hydridae/hyd.json` and
/// changed from the editor. A flag or a variable given to `hyd` wins over them.
struct EngineSettings
{
    /// The venv for the packages of the Python nodes (empty: none); used from the next start.
    std::string python_venv;
    /// Interrupt a synchronous Python call after this many milliseconds (0: never).
    std::uint32_t python_timeout_ms = 0;
    /// The language server for the editors' completion, a command line (empty: the usual ones).
    std::string lsp_command;
    /// More folders of libraries and abstractions, after `--lib` and HYDRIDAE_LIB_PATH; used from
    /// the next start.
    std::vector<std::string> lib_dirs;
    friend bool operator==(const EngineSettings &, const EngineSettings &) = default;
};

enum class Role : std::uint8_t {
    Editor, // holds the edit lock
    Viewer, // read-only
};

// ------------------------------------------------------------------ client -> engine

struct Hello
{
    std::uint32_t protocol = protocol_version;
    std::string client;
    std::optional<std::string> token;
    Role role = Role::Editor; // the engine grants Editor only if the lock is free
    friend bool operator==(const Hello &, const Hello &) = default;
};

namespace req {

// edits (editor only)
struct CreateNode
{
    std::string text;
    std::array<float, 2> pos{};
    friend bool operator==(const CreateNode &, const CreateNode &) = default;
};
/// Retype / change arguments: the node keeps its id and compatible connections.
struct SetText
{
    NodeId node;
    std::string text;
    friend bool operator==(const SetText &, const SetText &) = default;
};
struct DeleteNodes
{
    std::vector<NodeId> nodes;
    friend bool operator==(const DeleteNodes &, const DeleteNodes &) = default;
};
struct MoveNodes
{
    std::vector<std::pair<NodeId, std::array<float, 2>>> moves;
    friend bool operator==(const MoveNodes &, const MoveNodes &) = default;
};
struct Connect
{
    PortRef from, to;
    friend bool operator==(const Connect &, const Connect &) = default;
};
struct Disconnect
{
    PortRef from, to;
    friend bool operator==(const Disconnect &, const Disconnect &) = default;
};
struct Reorder
{
    PortRef from, to;
    std::uint32_t index = 0;
    friend bool operator==(const Reorder &, const Reorder &) = default;
};
/// Sets (value) or removes (nullopt) an attribute.
struct SetAttr
{
    NodeId node;
    std::string name;
    std::optional<Value> value;
    friend bool operator==(const SetAttr &, const SetAttr &) = default;
};
/// Places a node on the front panel (nullopt removes it from the panel).
struct SetPanel
{
    NodeId node;
    std::optional<PanelPlacement> panel;
    friend bool operator==(const SetPanel &, const SetPanel &) = default;
};
/// Places or removes several nodes on the front panel in one edit: one step of undo (X-27). A
/// C++ addition to protocol v5, appended after `TakeLock` so that the numbers of the others hold;
/// the Rust server does not know it (the client asks `Session::supports_panel_batch`).
struct SetPanels
{
    std::vector<std::pair<NodeId, std::optional<PanelPlacement>>> items;
    friend bool operator==(const SetPanels &, const SetPanels &) = default;
};
/// Inserts a fragment from `res::Fragment`, shifted by `offset`.
struct Paste
{
    std::string fragment;
    std::array<float, 2> offset{};
    friend bool operator==(const Paste &, const Paste &) = default;
};
/// Moves the nodes into a new embedded subpatch (`p`); answers `res::Created` with it.
struct Encapsulate
{
    std::vector<NodeId> nodes;
    friend bool operator==(const Encapsulate &, const Encapsulate &) = default;
};
struct Undo
{
    friend bool operator==(const Undo &, const Undo &) = default;
};
struct Redo
{
    friend bool operator==(const Redo &, const Redo &) = default;
};
struct New
{
    friend bool operator==(const New &, const New &) = default;
};
struct Open
{
    std::string path;
    friend bool operator==(const Open &, const Open &) = default;
};
// editor only, not undoable
/// Opens the embedded subpatch `node`: the session shows its graph (for every client).
struct EnterSub
{
    NodeId node;
    friend bool operator==(const EnterSub &, const EnterSub &) = default;
};
/// Back to the graph that holds the open subpatch.
struct ExitSub
{
    friend bool operator==(const ExitSub &, const ExitSub &) = default;
};
struct Save
{
    std::optional<std::string> path;
    friend bool operator==(const Save &, const Save &) = default;
};
struct SendValue
{
    PortRef to;
    Value value;
    friend bool operator==(const SendValue &, const SendValue &) = default;
};
// anyone (viewers only with `--viewers-control`)
/// The user operated a widget.
struct WidgetInput
{
    NodeId node;
    Value value;
    friend bool operator==(const WidgetInput &, const WidgetInput &) = default;
};
// anyone
struct Copy
{
    std::vector<NodeId> nodes;
    friend bool operator==(const Copy &, const Copy &) = default;
};
struct ListFiles
{
    std::string dir;
    friend bool operator==(const ListFiles &, const ListFiles &) = default;
};
struct TakeLock
{
    friend bool operator==(const TakeLock &, const TakeLock &) = default;
};
// anyone. X-30, an extension of protocol v5 (like SetPanels, X-27): only sent to an engine of this
// repository. What the parameters of a node type can be now (ports, devices): `res::Choices`.
struct ListChoices
{
    std::string type;
    friend bool operator==(const ListChoices &, const ListChoices &) = default;
};
// anyone. X-31, an extension like X-27: the text of a patch file under --root, for the preview of
// the file dialogs (`res::PatchText`; at most 2 MB, only `.hyp`).
struct ReadPatch
{
    std::string path;
    friend bool operator==(const ReadPatch &, const ReadPatch &) = default;
};
// anyone. X-32, an extension like X-27: every entry of a directory under --root (not only the
// patches, hidden ones excepted) with its size and time (`res::Dir`).
struct ListDir
{
    std::string dir;
    friend bool operator==(const ListDir &, const ListDir &) = default;
};
// editor. X-34: a message of the Language Server Protocol (its JSON body) for a language server
// the engine runs for this client on its machine; the server's messages come as `LspMessage`.
struct LspSend
{
    std::string body;
    friend bool operator==(const LspSend &, const LspSend &) = default;
};
// anyone. X-33: the root of the engine and the usual places of its machine under it (`res::Places`)
struct ListPlaces
{
    friend bool operator==(const ListPlaces &, const ListPlaces &) = default;
};
// anyone. X-35: the engine's settings and what it runs with (`res::EngineSettings`).
struct GetEngineSettings
{
    friend bool operator==(const GetEngineSettings &, const GetEngineSettings &) = default;
};
// editor. X-36: a value sent to an inlet that stands for an argument (`metro`'s interval): the
// value goes in, and the box text becomes `text` (the argument written) without the node being
// made again when only its arguments change, so it keeps running.
struct SendAndSet
{
    PortRef to;
    Value value;
    std::string text;
    friend bool operator==(const SendAndSet &, const SendAndSet &) = default;
};
// anyone. X-37: all the data a widget holds (a chart's series), for a file; `res::NodeData`.
struct ExportData
{
    NodeId node;
    friend bool operator==(const ExportData &, const ExportData &) = default;
};
// editor. X-35: new settings, saved by the engine; the answer is `res::EngineSettings`.
struct SetEngineSettings
{
    EngineSettings settings;
    friend bool operator==(const SetEngineSettings &, const SetEngineSettings &) = default;
};

// X-43: presets, the values of the document's input widgets stored under a name in the patch.
// anyone; the answer is `res::Presets`.
struct ListPresets
{
    friend bool operator==(const ListPresets &, const ListPresets &) = default;
};
// editor: the widgets' values now under `name` (replacing a preset of that name); `res::Presets`.
struct StorePreset
{
    std::string name;
    friend bool operator==(const StorePreset &, const StorePreset &) = default;
};
// as WidgetInput (the editor, viewers with --viewers-control): every widget of the preset that is
// still there gets its value, as if the user set it; `res::Ok`.
struct RecallPreset
{
    std::string name;
    friend bool operator==(const RecallPreset &, const RecallPreset &) = default;
};
// editor; `res::Presets`.
struct DeletePreset
{
    std::string name;
    friend bool operator==(const DeletePreset &, const DeletePreset &) = default;
};

// X-48, an extension like X-27: the files of the engine's machine for the editor's file tools
// (a CSV for `csv.read`, a chart's data saved there, copies between the machines). editor; a path
// as in `ListDir` (absolute, or from the root). At most `max_file_bytes`.
inline constexpr std::size_t max_file_bytes = std::size_t{32} << 20;
/// The bytes of a file (`res::FileData`).
struct ReadFile
{
    std::string path;
    friend bool operator==(const ReadFile &, const ReadFile &) = default;
};
/// Writes a file (`res::Ok`); one that is there is replaced only with `overwrite` (else the
/// error says it exists: `res::Error` starting with "exists:").
struct WriteFile
{
    std::string path;
    std::vector<std::uint8_t> data;
    bool overwrite = false;
    friend bool operator==(const WriteFile &, const WriteFile &) = default;
};
/// Makes a folder (`res::Ok`); its parent must be there; one that is there is an error starting
/// with "exists:".
struct MakeDir
{
    std::string path;
    friend bool operator==(const MakeDir &, const MakeDir &) = default;
};

} // namespace req

/// The wire variant number is the position here.
using Request = std::variant<
    req::CreateNode, req::SetText, req::DeleteNodes, req::MoveNodes, req::Connect, req::Disconnect,
    req::Reorder, req::SetAttr, req::SetPanel, req::Paste, req::Encapsulate, req::Undo, req::Redo,
    req::New, req::Open, req::EnterSub, req::ExitSub, req::Save, req::SendValue, req::WidgetInput,
    req::Copy, req::ListFiles, req::TakeLock, req::SetPanels, req::ListChoices, req::ReadPatch,
    req::ListDir, req::ListPlaces, req::LspSend, req::GetEngineSettings, req::SetEngineSettings,
    req::SendAndSet, req::ExportData, req::ListPresets, req::StorePreset, req::RecallPreset,
    req::DeletePreset, req::ReadFile, req::WriteFile, req::MakeDir>;

/// Whether the request needs the edit lock.
bool needs_editor(const Request &r) noexcept;

struct ClientRequest
{
    ReqId id = 0;
    Request req;
    friend bool operator==(const ClientRequest &, const ClientRequest &) = default;
};
/// Observe values leaving an outlet, at most `max_rate_hz` updates per second (latest wins).
struct Subscribe
{
    SubId sub = 0;
    PortRef outlet;
    float max_rate_hz = 0;
    friend bool operator==(const Subscribe &, const Subscribe &) = default;
};
struct Unsubscribe
{
    SubId sub = 0;
    friend bool operator==(const Unsubscribe &, const Unsubscribe &) = default;
};

/// X-41, an extension of protocol v5: what a client of this repository takes besides it, sent
/// right after `Hello` (an engine that does not know the message skips the frame, and the client
/// gets plain v5). Until it arrives the engine sends plain v5.
struct Options
{
    /// Strip charts (`chart`) as `UiSeries` with only the new points, not `UiStates`.
    bool series = false;
    /// The arrays of widget states (`UiStates`, `UiSeries`) as f32.
    bool f32 = false;
    /// Frames worth it as `Packed` (zlib).
    bool compress = false;
    /// At most this many sends of values and widget states per second; 0: as the engine goes.
    float max_rate_hz = 0;
    friend bool operator==(const Options &, const Options &) = default;
};

using ClientMsg = std::variant<Hello, ClientRequest, Subscribe, Unsubscribe, Options>;

// ------------------------------------------------------------------ responses

struct FileEntry
{
    std::string name;
    bool is_dir = false;
    friend bool operator==(const FileEntry &, const FileEntry &) = default;
};

namespace res {

struct Ok
{
    friend bool operator==(const Ok &, const Ok &) = default;
};
struct Error
{
    std::string message;
    friend bool operator==(const Error &, const Error &) = default;
};
struct Created
{
    NodeId node;
    friend bool operator==(const Created &, const Created &) = default;
};
struct Pasted
{
    std::vector<NodeId> nodes;
    friend bool operator==(const Pasted &, const Pasted &) = default;
};
/// Patch JSON of the copied nodes (also usable as clipboard text).
struct Fragment
{
    std::string json;
    friend bool operator==(const Fragment &, const Fragment &) = default;
};
struct Files
{
    std::string dir;
    std::vector<FileEntry> entries;
    friend bool operator==(const Files &, const Files &) = default;
};
/// An entry of `res::Dir` (X-32): the size in bytes (0 for a directory) and the time of the last
/// change in seconds since 1970.
struct DirEntry
{
    std::string name;
    bool is_dir = false;
    std::uint64_t size = 0;
    std::int64_t modified = 0;
    friend bool operator==(const DirEntry &, const DirEntry &) = default;
};
/// The answer to `ListDir` (X-32): directories first, then by name.
struct Dir
{
    std::string dir;
    std::vector<DirEntry> entries;
    friend bool operator==(const Dir &, const Dir &) = default;
};
/// A place of the file dialog (X-33): `section` "system" (home, desktop, documents…) or "volume"
/// (a mounted file system); `path` under the root ("" is the root itself).
struct Place
{
    std::string section;
    std::string name;
    std::string path;
    friend bool operator==(const Place &, const Place &) = default;
};
/// The answer to `ListPlaces` (X-33): the root as an absolute path on the engine's machine and the
/// places that lie under it.
struct Places
{
    std::string root;
    std::vector<Place> places;
    friend bool operator==(const Places &, const Places &) = default;
};
/// The answer to `GetEngineSettings` and `SetEngineSettings` (X-35): the settings as saved, and
/// what the engine runs with now.
struct EngineSettings
{
    protocol::EngineSettings settings;
    std::string file;      // where they are kept, on the engine's machine
    std::string python;    // the version of the Python built in ("": built without Python)
    std::string venv;      // the venv in use now ("": none)
    std::string venv_from; // where that came from: "--python-venv", "HYDRIDAE_VENV", "settings"…
    std::string lsp;       // the language server that would start now ("": none found)
    bool restart = false;  // the saved settings differ from what runs until `hyd` restarts
    std::vector<std::string> notes; // why, and what else the user should know
    friend bool operator==(const EngineSettings &, const EngineSettings &) = default;
};
/// The answer to `ExportData` (X-37): the data, and the wall-clock time of the engine's logical
/// time 0 in nanoseconds since the Unix epoch (a chart's times are logical seconds).
struct NodeData
{
    NodeId node;
    std::int64_t wall_base_ns = 0;
    Value data;
    friend bool operator==(const NodeData &, const NodeData &) = default;
};
/// The answer to the preset requests (X-43): the names of the document's presets, in order.
struct Presets
{
    std::vector<std::string> names;
    friend bool operator==(const Presets &, const Presets &) = default;
};
/// The answer to `ReadFile` (X-48).
struct FileData
{
    std::string path;
    std::vector<std::uint8_t> data;
    friend bool operator==(const FileData &, const FileData &) = default;
};
/// The answer to `ReadPatch` (X-31).
struct PatchText
{
    std::string path;
    std::string json;
    friend bool operator==(const PatchText &, const PatchText &) = default;
};
/// The answer to `ListChoices` (X-30).
struct Choices
{
    std::string type;
    std::vector<ParamChoices> params;
    friend bool operator==(const Choices &, const Choices &) = default;
};

} // namespace res

using Response = std::variant<res::Ok, res::Error, res::Created, res::Pasted, res::Fragment,
                              res::Files, res::Choices, res::PatchText, res::Dir, res::Places,
                              res::EngineSettings, res::NodeData, res::Presets, res::FileData>;

// ------------------------------------------------------------------ engine -> client

struct DocInfo
{
    std::optional<std::string> path; // relative to the engine's patch root
    std::string name;
    bool dirty = false;
    bool can_undo = false;
    bool can_redo = false;
    friend bool operator==(const DocInfo &, const DocInfo &) = default;
};

struct NodeView
{
    NodeId id;
    std::string ty;
    std::string text; // box text: type, args and attrs
    std::array<float, 2> pos{};
    Ports ports;
    std::optional<std::string> error;
    std::optional<std::string> status; // `connected`, `listening on :9000`…
    std::vector<Value> args;
    std::map<std::string, Value> attrs;
    std::optional<std::string> widget; // widget kind for UI nodes
    std::optional<PanelPlacement> panel;
    friend bool operator==(const NodeView &, const NodeView &) = default;
};

/// One level of the path to the graph a snapshot shows: a subpatch that is open.
struct ScopeStep
{
    NodeId node; // the subpatch node, as the snapshot one level up knows it
    std::string name;
    friend bool operator==(const ScopeStep &, const ScopeStep &) = default;
};

struct Diff;

struct Snapshot
{
    std::uint64_t revision = 0;
    DocInfo doc;
    std::vector<ScopeStep> scope; // open subpatches, outermost first
    std::vector<NodeView> nodes;
    std::vector<Connection> connections;

    /// Changes from `*this` to `next`; nullopt if nothing changed.
    std::optional<Diff> diff(const Snapshot &next) const;
    void apply(Diff d);
    const NodeView *node(NodeId id) const noexcept;
    friend bool operator==(const Snapshot &, const Snapshot &) = default;
};

struct Diff
{
    std::uint64_t revision = 0;
    std::optional<DocInfo> doc;
    std::vector<NodeView> upserted;
    std::vector<NodeId> removed;
    std::optional<std::vector<Connection>> connections; // the full list, if it changed

    bool is_empty() const noexcept
    {
        return !doc && upserted.empty() && removed.empty() && !connections;
    }
    friend bool operator==(const Diff &, const Diff &) = default;
};

struct Welcome
{
    std::string engine_version;
    std::uint64_t session = 0;
    Role role = Role::Viewer;
    std::optional<std::string> editor;
    std::vector<NodeDoc> node_types;
    Snapshot snapshot;
    std::vector<std::pair<NodeId, Value>> ui_states;
    bool viewers_control = false; // whether viewers may operate widgets
    friend bool operator==(const Welcome &, const Welcome &) = default;
};

struct Rejected
{
    std::string reason;
    friend bool operator==(const Rejected &, const Rejected &) = default;
};
struct Reply
{
    ReqId id = 0;
    Response result;
    friend bool operator==(const Reply &, const Reply &) = default;
};
struct Values
{
    std::vector<std::pair<SubId, Value>> items;
    friend bool operator==(const Values &, const Values &) = default;
};
struct Log
{
    std::optional<NodeId> node;
    std::string text;
    friend bool operator==(const Log &, const Log &) = default;
};
/// A node's error (nullopt: cleared).
struct NodeStatus
{
    NodeId node;
    std::optional<std::string> error;
    friend bool operator==(const NodeStatus &, const NodeStatus &) = default;
};
/// A short state text of a node (device connection etc.).
struct NodeInfo
{
    NodeId node;
    std::optional<std::string> status;
    friend bool operator==(const NodeInfo &, const NodeInfo &) = default;
};
/// Widget states that changed (rate-limited).
struct UiStates
{
    std::vector<std::pair<NodeId, Value>> items;
    friend bool operator==(const UiStates &, const UiStates &) = default;
};
/// The set of node types changed (library reload).
struct NodeTypes
{
    std::vector<NodeDoc> items;
    friend bool operator==(const NodeTypes &, const NodeTypes &) = default;
};
/// The edit lock changed.
struct Lock
{
    std::optional<std::string> editor;
    Role you = Role::Viewer;
    friend bool operator==(const Lock &, const Lock &) = default;
};

/// X-34: a message of the language server the engine runs for this client (its JSON body); only
/// to a client that has sent `LspSend`.
struct LspMessage
{
    std::string body;
    friend bool operator==(const LspMessage &, const LspMessage &) = default;
};

/// X-41: the points of one series of a strip chart. On the wire: the count n, then x[0] as f64,
/// then the n offsets x[i] - x[0] and the n values y[i], f32 or f64 as `UiSeries::f32` says.
struct SeriesPoints
{
    std::vector<double> x, y;
    friend bool operator==(const SeriesPoints &, const SeriesPoints &) = default;
};
/// X-41: a strip chart's change. `reset`: the series replace what the client holds (as a
/// `UiStates` would: thinned); else they are appended (points older than what the client holds
/// are dropped: a frame may repeat points of a state it already has). Then the client drops the
/// points with x < `keep_from`. The client keeps the state as `UiStates` has it: a list of
/// `[x, y]` arrays, one per series.
struct SeriesUpdate
{
    NodeId node;
    bool reset = false;
    double keep_from = 0;
    std::vector<SeriesPoints> series;
    friend bool operator==(const SeriesUpdate &, const SeriesUpdate &) = default;
};
/// X-41: only to a client that asked for `Options::series`.
struct UiSeries
{
    bool f32 = false;
    std::vector<SeriesUpdate> items;
    friend bool operator==(const UiSeries &, const UiSeries &) = default;
};
/// X-41: another message, encoded and compressed (zlib, as Qt's qCompress has it: the size as a
/// big-endian u32, then the zlib stream). Only to a client that asked for `Options::compress`.
struct Packed
{
    std::vector<std::uint8_t> zlib;
    friend bool operator==(const Packed &, const Packed &) = default;
};

using ServerMsg = std::variant<Welcome, Rejected, Reply, Snapshot, Diff, Values, Log, NodeStatus,
                               NodeInfo, UiStates, NodeTypes, Lock, LspMessage, UiSeries, Packed>;

} // namespace hy::protocol
