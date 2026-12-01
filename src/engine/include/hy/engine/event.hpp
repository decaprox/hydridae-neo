// What the engine reports to the outside world: console, clients, tests (03-engine §2).
#pragma once

#include <optional>
#include <string>

#include "hy/core/graph.hpp"

namespace hy {

struct EngineEvent
{
    enum class Kind {
        Log,        // `node` (may be empty) and `text`
        NodeError,  // `node` and `text` (the message)
        NodeOk,     // `node`: the error is gone
        NodeStatus, // `node` and `status` (empty = cleared)
    };
    Kind kind = Kind::Log;
    std::optional<NodeId> node;
    std::string text;
    std::optional<std::string> status;

    static EngineEvent log(std::optional<NodeId> node, std::string text)
    {
        return {Kind::Log, node, std::move(text), std::nullopt};
    }
    static EngineEvent node_error(NodeId node, std::string message)
    {
        return {Kind::NodeError, node, std::move(message), std::nullopt};
    }
    static EngineEvent node_ok(NodeId node) { return {Kind::NodeOk, node, {}, std::nullopt}; }
    static EngineEvent node_status(NodeId node, std::optional<std::string> status)
    {
        return {Kind::NodeStatus, node, {}, std::move(status)};
    }

    friend bool operator==(const EngineEvent &, const EngineEvent &) = default;
};

} // namespace hy
