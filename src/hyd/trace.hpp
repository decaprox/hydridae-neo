// `hyd trace`: runs a patch on a virtual clock and prints what happened, line by line
// (08-testing-conformance §3.1; the reference is rust:crates/hyd/src/trace.rs).
//
// The output is reproducible (no real time, no sleeping, a fixed wall-clock base) and is compared
// byte for byte with the Rust oracle. Each line is `T_MS<TAB>KIND<TAB>WHO<TAB>TEXT`.
#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/graph.hpp"
#include "hy/engine/engine.hpp"
#include "hy/engine/time.hpp"

namespace hy::hyd {

/// Type of the nodes that record what arrives at a probed outlet.
inline constexpr std::string_view probe_type = "__probe";

/// An outlet to watch: `NODE:OUTLET`.
struct ProbeSpec
{
    NodeId node;
    std::uint16_t outlet = 0;
    /// Error: "`s` is not NODE:OUTLET".
    static std::expected<ProbeSpec, std::string> parse(std::string_view s);
    friend bool operator==(const ProbeSpec &, const ProbeSpec &) = default;
};

struct TraceOptions
{
    double until_ms = 1000;
    std::optional<std::filesystem::path> script;
    std::vector<ProbeSpec> probes;
    std::int64_t wall_base = 0; // ns since the epoch of logical time zero
    /// A trace that needs more steps than this does not settle (a node reschedules itself at once).
    std::uint64_t max_steps = 10'000'000;
};

/// One action of a script: `send`, `ui`, `attr` or `load`.
struct Action
{
    enum class Kind { Send, Ui, Attr, Load } kind = Kind::Send;
    NodeId node;
    std::uint16_t inlet = 0;
    std::string name; // attr name
    Value value;
    std::filesystem::path path; // load
    friend bool operator==(const Action &, const Action &) = default;
};

struct Step
{
    Time at;
    Action action;
    friend bool operator==(const Step &, const Step &) = default;
};

/// Registers the `__probe` node type (internal: names starting with `__` are not shown to clients).
void register_probe(Registry &r);

/// A value written like box arguments: nothing is a bang, one word is that value (`bang` is a bang,
/// not the symbol), several words are a list.
std::expected<Value, std::string> parse_script_value(std::string_view text);

/// The steps of a script in time order (lines of one time keep their order). Errors are
/// `file:line: message`.
std::expected<std::vector<Step>, std::string> parse_script(std::string_view text,
                                                           std::string_view file);

/// Runs `patch` with the steps and returns the trace text.
std::expected<std::string, std::string>
trace(Registry registry, Patch patch, const std::vector<Step> &steps, const TraceOptions &opts);

/// `hyd trace`: reads the patch and the script, runs them and returns the trace text.
std::expected<std::string, std::string>
run_trace(Registry registry, const std::filesystem::path &patch, const TraceOptions &opts);

/// Reads and parses a patch file; errors are `path: message`.
std::expected<Patch, std::string> read_patch_file(const std::filesystem::path &path);

} // namespace hy::hyd
