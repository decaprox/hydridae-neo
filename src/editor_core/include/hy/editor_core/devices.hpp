// The model of the Devices window (06-editor §10) and of the engine's file dialog (§2). Qt-free.
#pragma once

#include <string>
#include <vector>

#include "hy/protocol/messages.hpp"

namespace hy::editor {

struct DeviceRow
{
    NodeId id;
    std::string text;
    std::string status;
    std::string error;
    friend bool operator==(const DeviceRow &, const DeviceRow &) = default;
};

/// Nodes of the categories `device`, `midi`, `osc` and `net` (by their node type's category),
/// in id order.
std::vector<DeviceRow> device_rows(const protocol::Snapshot &snap,
                                   const std::vector<NodeDoc> &types);

/// The directory above `dir` ("" for the root, which is "." or empty).
std::string parent_dir(const std::string &dir);
/// `dir/name` without a leading "./".
std::string join_path(const std::string &dir, const std::string &name);

} // namespace hy::editor
