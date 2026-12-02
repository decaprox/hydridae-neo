// The plugin loader (ADR-0014, 07 §2): opens a shared library with the v2 ABI and registers its
// node types. Scheduler thread only.
#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "hy/engine/engine.hpp"

namespace hy::plugin {

/// What a load registered.
struct PluginInfo
{
    std::filesystem::path path;
    std::string name;
    std::string version;
    std::vector<std::string> types;   // registered
    std::vector<std::string> skipped; // the name was taken by another type
};

/// An opened plugin library; factories and node instances keep it loaded.
struct Library;

/// "the plugin uses plugin ABI version N, this engine uses 2: rebuild it against the same
/// hy_plugin.h", or nothing when `found` is ours.
std::optional<std::string> check_abi(std::uint32_t found);

/// Opens `path`, checks the ABI, registers every node type whose name is free. Errors are prefixed
/// with the path.
std::expected<PluginInfo, std::string> load(Registry &registry, const std::filesystem::path &path);

/// Keeps track of the plugins loaded into one engine and reloads them when their files change.
class Host
{
public:
    /// load() into the engine's registry, remembering the file for reload_changed().
    std::expected<PluginInfo, std::string> load(Engine &engine, const std::filesystem::path &path);
    /// Every plugin whose file changed (time or size) since it was loaded is loaded again from a
    /// temporary copy; its types are replaced and its nodes recreated with their state. A plugin
    /// that fails to reload keeps its old version. Returns one log line per plugin it looked at
    /// again.
    std::vector<std::string> reload_changed(Engine &engine);
    const std::vector<PluginInfo> &plugins() const noexcept { return infos_; }
    /// The private copy plugin `plugin` (index in plugins()) was opened from: the host loads a
    /// copy, so that the file itself may be overwritten while it is loaded. The copy is deleted
    /// right after dlopen; the name stays in the process's list of libraries.
    const std::filesystem::path &mapped_file(std::size_t plugin) const;

private:
    struct Entry;
    std::vector<std::shared_ptr<Entry>> entries_;
    std::vector<PluginInfo> infos_;
};

} // namespace hy::plugin
