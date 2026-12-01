// Graph model: node definitions and connections. Pure data, no runtime (02-core §6).
#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "hy/core/value.hpp"

namespace hy {

/// Attributes not shown in the box text and kept when the text is edited.
inline constexpr std::array<std::string_view, 2> hidden_attrs{"code", "size"};

struct NodeId
{
    std::uint32_t v = 0;
    friend auto operator<=>(const NodeId &, const NodeId &) = default;
};

/// A port of a node: an outlet as a source, an inlet as a target. Order: (node, port).
struct PortRef
{
    NodeId node;
    std::uint16_t port = 0;
    friend auto operator<=>(const PortRef &, const PortRef &) = default;
};

struct PanelPlacement
{
    std::array<float, 2> pos{};
    std::array<float, 2> size{};
    friend bool operator==(const PanelPlacement &, const PanelPlacement &) = default;
};

struct Connection
{
    PortRef from;
    PortRef to;
    std::uint32_t order = 0; // fan-out order among connections of the same outlet
    friend bool operator==(const Connection &, const Connection &) = default;
};

class Graph;

struct NodeDef
{
    NodeId id;
    std::string ty;
    std::vector<Value> args;
    Attrs attrs;
    std::array<float, 2> pos{};
    std::optional<PanelPlacement> panel;
    /// Graph of an embedded subpatch (type `p`); null for every other node. Shared and immutable:
    /// to change it, build a modified copy of the graph (copying a NodeDef stays cheap).
    std::shared_ptr<const Graph> sub;

    NodeDef() = default;
    NodeDef(std::string_view type, std::vector<Value> arguments = {})
        : ty(type)
        , args(std::move(arguments))
    {}

    /// Box text, e.g. `metro 100 @autostart`; hidden_attrs are left out.
    std::string text() const;

    friend bool operator==(const NodeDef &, const NodeDef &);
};

struct GraphError
{
    enum class Kind { NoNode, DuplicateNode, DuplicateConnection, NoConnection };
    Kind kind = Kind::NoNode;
    NodeId node; // for NoNode and DuplicateNode
    /// "no node #N", "node #N already exists", "connection already exists", "no such connection".
    std::string message() const;
    friend bool operator==(const GraphError &, const GraphError &) = default;
};

/// A value: copied whole (undo keeps copies). Ids are never reused.
class Graph
{
public:
    Graph() = default;

    /// Nodes ordered by id.
    const std::map<NodeId, NodeDef> &nodes() const noexcept { return nodes_; }
    const NodeDef *node(NodeId id) const noexcept;
    NodeDef *node_mut(NodeId id) noexcept;
    const std::vector<Connection> &connections() const noexcept { return connections_; }
    std::size_t size() const noexcept { return nodes_.size(); }
    bool empty() const noexcept { return nodes_.empty(); }

    /// Assigns a fresh id (max(next_id, 1)); ids are never reused within a graph.
    NodeId add_node(NodeDef def);
    /// Inserts with the id it already has (loading a patch). Duplicate: DuplicateNode.
    std::expected<void, GraphError> insert_node(NodeDef def);
    /// Removes the node and all its connections.
    std::expected<NodeDef, GraphError> remove_node(NodeId id);

    /// Appends to the end of the outlet's fan-out order. Port numbers are not validated.
    std::expected<Connection, GraphError> connect(PortRef from, PortRef to);
    /// Same with an explicit order (loading a patch).
    std::expected<void, GraphError> insert_connection(Connection c);
    std::expected<void, GraphError> disconnect(PortRef from, PortRef to);
    /// Moves `from -> to` to position min(index, n-1) among the outlet's targets and renumbers the
    /// outlet's connections 0..n.
    std::expected<void, GraphError> reorder(PortRef from, PortRef to, std::size_t index);
    /// Sets the order without renumbering.
    std::expected<void, GraphError> set_order(PortRef from, PortRef to, std::uint32_t order);

    /// Connections leaving `from`, sorted by (order, to).
    std::vector<Connection> outgoing(PortRef from) const;
    /// Canonical order: by (from, order, to).
    std::vector<Connection> sorted_connections() const;
    /// Keeps connections for which `keep` is true; returns the removed ones.
    std::vector<Connection> retain_connections(const std::function<bool(const Connection &)> &keep);

    friend bool operator==(const Graph &, const Graph &);

private:
    std::map<NodeId, NodeDef> nodes_;
    std::vector<Connection> connections_;
    std::uint32_t next_id_ = 1;
};

} // namespace hy

template <>
struct std::hash<hy::NodeId>
{
    std::size_t operator()(const hy::NodeId &id) const noexcept
    {
        return std::hash<std::uint32_t>{}(id.v);
    }
};

template <>
struct std::hash<hy::PortRef>
{
    std::size_t operator()(const hy::PortRef &p) const noexcept
    {
        return (static_cast<std::size_t>(p.node.v) << 16) ^ p.port;
    }
};
