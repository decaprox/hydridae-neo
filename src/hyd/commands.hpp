// The simple commands of `hyd`: check, fmt, libs, list-nodes (03-engine §12-13;
// rust:crates/hyd/src/main.rs and libs.rs). Each returns the text it prints so that tests need no
// process.
#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "libs.hpp"

namespace hy::hyd {

struct CommandResult
{
    std::string out; // for stdout
    bool ok = true;  // false: exit code 1
};

/// Loads a patch and reports problems line by line (`path: problem`), or `path: ok (N nodes, M
/// connections)`. Error (exit code 2): the file cannot be read or parsed.
std::expected<CommandResult, std::string> check(Registry registry,
                                                const std::filesystem::path &patch);

/// Rewrites a patch in canonical form (`path: rewritten`); with `check_only` only says
/// `path: not canonical` and fails. A canonical file prints nothing.
std::expected<CommandResult, std::string> fmt(const std::filesystem::path &patch, bool check_only);

/// `hyd docs`: the Markdown reference goes to `out` (or into `CommandResult::out` without it), a
/// help patch per node type into `patches`. Progress lines (`wrote …`) are in `log` (stderr).
struct DocsResult
{
    std::string out;
    std::string log;
};
std::expected<DocsResult, std::string> docs(const Registry &registry,
                                            const std::optional<std::filesystem::path> &out,
                                            const std::optional<std::filesystem::path> &patches);

/// `hyd libs`: the search path, libraries, loose abstractions and problems.
std::string describe_libs(const std::vector<std::filesystem::path> &dirs,
                          const std::vector<std::filesystem::path> &plugins = {});

/// `hyd list-nodes [--category]`.
std::string list_nodes(const Registry &registry, const std::optional<std::string> &category);

} // namespace hy::hyd
