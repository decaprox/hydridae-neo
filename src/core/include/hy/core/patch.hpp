// Patch file `.hyp` version 2: canonical writer, reader, migrations (02-core §7, ADR-0004).
#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/graph.hpp"

namespace hy {

inline constexpr std::string_view patch_format = "hydridae.patch";
/// Current format version. Bump together with a migration in patch.cpp.
inline constexpr std::uint32_t patch_version = 2;

struct PatchError
{
    enum class Kind { Json, WrongFormat, NoVersion, TooNew, Graph, NotSerializable };
    Kind kind = Kind::Json;
    /// Full text, e.g. `patch version 99 is newer than supported version 2`.
    std::string message;
    std::uint64_t found = 0; // TooNew: the version in the file
    friend bool operator==(const PatchError &, const PatchError &) = default;
};

struct PatchMeta
{
    std::string name;
    std::string description;
    std::string args; // argument syntax when used as an abstraction; not written when empty
    std::string saved_with;
    friend bool operator==(const PatchMeta &, const PatchMeta &) = default;
};

struct PanelSettings
{
    std::array<float, 2> size{};
    friend bool operator==(const PanelSettings &, const PanelSettings &) = default;
};

/// A named set of widget values (X-43): what the input widgets of the document showed when it was
/// stored. A widget is found by its path of ids from the document (`[id]`, or `[p, id]` inside
/// subpatch `p`…); the value is its ui_state.
struct PresetValue
{
    std::vector<NodeId> path;
    Value value;
    friend bool operator==(const PresetValue &, const PresetValue &) = default;
};
struct Preset
{
    std::string name;
    std::vector<PresetValue> values;
    friend bool operator==(const Preset &, const Preset &) = default;
};

/// A patch: the graph plus document-level data.
struct Patch
{
    PatchMeta meta;
    std::optional<PanelSettings> panel;
    Graph graph;
    /// X-43: a new optional key `presets`, written last and only when not empty (the Rust editor
    /// does not read such files).
    std::vector<Preset> presets;

    /// Parses a patch, applying migrations from older versions. Order of checks: `format`,
    /// `version` (missing/invalid, too new), then the structure (unknown field = error), then the
    /// graph (duplicate node, dangling or duplicate connection = error, also inside subpatches).
    static std::expected<Patch, PatchError> from_json_str(std::string_view text);

    /// Canonical form: nodes by id, connections by (from, order, to), 2-space indent, trailing
    /// newline; the same bytes as the Rust version. Non-finite numbers and non-light values are
    /// errors.
    std::expected<std::string, PatchError> to_json_string() const;

    friend bool operator==(const Patch &, const Patch &) = default;
};

/// What Copy puts on the clipboard (04 §5): a patch of the nodes `ids` of `g` and the connections
/// between them, as its file text. The engine's `Copy` and a patch open for reference make it
/// alike. An id that is not in `g` is skipped.
std::expected<std::string, std::string> fragment_json(const Graph &g, std::span<const NodeId> ids);

} // namespace hy
