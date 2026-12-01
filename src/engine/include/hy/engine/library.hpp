// Libraries of abstractions: `.hyp` files used as node types, manifests, hot reload
// (03-engine §12, ADR-0009).
//
// Search path: the directories given to Libraries::load (`hyd --lib`, HYDRIDAE_LIB_PATH). In one
//  - `name.hyp` is the abstraction `name`; a subdirectory is a namespace: `dir/name.hyp` is
//    `dir/name`; a subdirectory with a `hylib.toml` is a library whose abstractions are
//    `<library name>/<path>`. Files whose name starts with `_` are private and skipped.
// A library whose requirements are not met (missing, wrong version, cycle) is not loaded and says
// why; everything else still loads.
#pragma once

#include <chrono>
#include <compare>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "hy/engine/node.hpp"

namespace hy {

class Engine;

inline constexpr std::string_view manifest_file = "hylib.toml";
inline constexpr std::string_view patch_extension = ".hyp";

/// `major.minor.patch`; missing parts are 0, a pre-release or build suffix after `-`/`+` is
/// ignored.
struct Version
{
    std::uint64_t major = 0, minor = 0, patch = 0;
    /// Error: "`s` is not a version".
    static std::expected<Version, std::string> parse(std::string_view s);
    std::string to_string() const;
    friend auto operator<=>(const Version &, const Version &) = default;
};

/// Comparators joined by commas, all must hold: `>=1.0`, `<2`, `=1.2.3`, `>`, `<=`; `^1.2`
/// (compatible: `>=1.2.0 <2.0.0`; `^0.2` = `>=0.2.0 <0.3.0`; `^0.0.3` = `>=0.0.3 <0.0.4`), `~1.2`
/// (`>=1.2.0 <1.3.0`), `*` or empty (any). A bare `1.2` means `^1.2`.
class Requirement
{
public:
    static std::expected<Requirement, std::string> parse(std::string_view s);
    bool matches(const Version &v) const;
    /// The text as written; `*` when empty.
    std::string to_string() const { return text_.empty() ? "*" : text_; }

private:
    enum class Op { Ge, Gt, Le, Lt, Eq };
    std::vector<std::pair<Op, Version>> comparators_;
    std::string text_;
};

/// A parsed `hylib.toml`: `name` (default: the directory name), `version` (default 0.0.0),
/// `description`, `requires = ["name requirement", …]`; unknown fields are errors.
struct Manifest
{
    std::string name;
    Version version;
    std::string description;
    std::vector<std::pair<std::string, Requirement>> requires_;

    static std::expected<Manifest, std::string> parse(std::string_view text,
                                                      std::string_view dir_name);
};

/// What a library looks like to the outside.
struct LibraryInfo
{
    std::string name;
    Version version;
    std::string description;
    std::filesystem::path dir;
    std::vector<std::pair<std::string, Requirement>> requires_;
    std::vector<std::string> abstractions; // by type name, sorted
    std::optional<std::string> disabled;   // why the library is not loaded
};

/// Orders out the libraries: the same name twice - the first wins; unmet requirements disable a
/// library and, repeatedly, whatever needs it; dependency cycles disable their members. Returns
/// problems that belong to no single library (`libraries require each other: a, b`).
std::vector<std::string> resolve_libraries(std::vector<LibraryInfo> &libs);

/// `prefix/path/without/extension` (or without the prefix) for a patch `file` under `root`.
std::string library_type_name(std::optional<std::string_view> prefix,
                              const std::filesystem::path &root, const std::filesystem::path &file);

/// Libraries and abstractions found in the search path, registered in a Registry.
class Libraries
{
public:
    /// Scans `dirs` and registers every abstraction. Problems are returned, they are not fatal.
    static std::pair<Libraries, std::vector<std::string>>
    load(Registry &registry, const std::vector<std::filesystem::path> &dirs);

    const std::vector<LibraryInfo> &libraries() const noexcept { return libraries_; }
    /// Node types the abstractions provide, sorted.
    std::vector<std::string> types() const;
    /// Whether anything changed on disk since the last load (stats files, parses nothing).
    bool changed() const;
    /// Rescans, re-registers what changed, forgets what is gone and recreates the nodes that use
    /// them (the state of everything else is kept). Returns lines for the log.
    std::vector<std::string> reload_changed(Engine &engine);

private:
    using Mtime = std::optional<std::filesystem::file_time_type>;
    struct Found;
    struct Scan;
    static Scan scan(const std::vector<std::filesystem::path> &dirs);
    static std::map<std::filesystem::path, Mtime>
    signature(const std::vector<std::filesystem::path> &dirs);
    void register_found(Registry &registry, const std::vector<Found> &found,
                        std::vector<std::string> &problems);

    std::vector<std::filesystem::path> dirs_;
    std::map<std::string, std::pair<std::filesystem::path, Mtime>> types_;
    std::map<std::filesystem::path, Mtime> seen_;
    std::vector<LibraryInfo> libraries_;
};

} // namespace hy
