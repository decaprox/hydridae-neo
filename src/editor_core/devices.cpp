#include "hy/editor_core/devices.hpp"

#include <algorithm>

namespace hy::editor {

std::vector<DeviceRow> device_rows(const protocol::Snapshot &snap,
                                   const std::vector<NodeDoc> &types)
{
    const auto is_device_category = [](const std::string &c) {
        return c == "device" || c == "midi" || c == "osc" || c == "net";
    };
    std::vector<DeviceRow> rows;
    for (const protocol::NodeView &n : snap.nodes) {
        const auto doc = std::ranges::find_if(types, [&](const NodeDoc &d) {
            return d.name == n.ty || std::ranges::contains(d.aliases, n.ty);
        });
        if (doc == types.end() || !is_device_category(doc->category))
            continue;
        rows.push_back({n.id, n.text, n.status.value_or(""), n.error.value_or("")});
    }
    return rows;
}

std::string parent_dir(const std::string &dir)
{
    if (dir.empty() || dir == ".")
        return "";
    if (dir == "/")
        return "/"; // the top stays the top
    const auto slash = dir.find_last_of('/');
    if (slash == 0)
        return "/"; // "/home" -> "/"
    return slash == std::string::npos ? std::string() : dir.substr(0, slash);
}

std::string join_path(const std::string &dir, const std::string &name)
{
    if (dir.empty() || dir == ".")
        return name;
    if (dir.ends_with('/'))
        return dir + name; // "/" + "etc"
    return dir + "/" + name;
}

} // namespace hy::editor
