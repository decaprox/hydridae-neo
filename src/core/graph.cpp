#include "hy/core/graph.hpp"

#include <algorithm>
#include <tuple>

#include "hy/core/text.hpp"

namespace hy {

std::string NodeDef::text() const
{
    Attrs visible;
    for (const auto &[k, v] : attrs)
        if (std::ranges::find(hidden_attrs, k) == hidden_attrs.end())
            visible.emplace(k, v);
    return format_box(ty, args, visible);
}

bool operator==(const NodeDef &a, const NodeDef &b)
{
    const bool same_sub = a.sub == b.sub || (a.sub && b.sub && *a.sub == *b.sub);
    return a.id == b.id && a.ty == b.ty && a.args == b.args && a.attrs == b.attrs &&
           a.pos == b.pos && a.panel == b.panel && same_sub;
}

std::string GraphError::message() const
{
    switch (kind) {
    case Kind::NoNode:
        return "no node #" + std::to_string(node.v);
    case Kind::DuplicateNode:
        return "node #" + std::to_string(node.v) + " already exists";
    case Kind::DuplicateConnection:
        return "connection already exists";
    case Kind::NoConnection:
        return "no such connection";
    }
    return {};
}

bool operator==(const Graph &a, const Graph &b)
{
    return a.nodes_ == b.nodes_ && a.connections_ == b.connections_ && a.next_id_ == b.next_id_;
}

const NodeDef *Graph::node(NodeId id) const noexcept
{
    const auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

NodeDef *Graph::node_mut(NodeId id) noexcept
{
    const auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

NodeId Graph::add_node(NodeDef def)
{
    const NodeId id{std::max<std::uint32_t>(next_id_, 1)};
    next_id_ = id.v + 1;
    def.id = id;
    nodes_.insert_or_assign(id, std::move(def));
    return id;
}

std::expected<void, GraphError> Graph::insert_node(NodeDef def)
{
    if (nodes_.contains(def.id))
        return std::unexpected(GraphError{GraphError::Kind::DuplicateNode, def.id});
    next_id_ = std::max(next_id_, def.id.v + 1);
    const NodeId id = def.id;
    nodes_.emplace(id, std::move(def));
    return {};
}

std::expected<NodeDef, GraphError> Graph::remove_node(NodeId id)
{
    const auto it = nodes_.find(id);
    if (it == nodes_.end())
        return std::unexpected(GraphError{GraphError::Kind::NoNode, id});
    NodeDef def = std::move(it->second);
    nodes_.erase(it);
    std::erase_if(connections_,
                  [id](const Connection &c) { return c.from.node == id || c.to.node == id; });
    return def;
}

std::expected<Connection, GraphError> Graph::connect(PortRef from, PortRef to)
{
    for (const NodeId n : {from.node, to.node})
        if (!nodes_.contains(n))
            return std::unexpected(GraphError{GraphError::Kind::NoNode, n});
    std::uint32_t order = 0;
    for (const Connection &c : connections_) {
        if (c.from == from && c.to == to)
            return std::unexpected(GraphError{GraphError::Kind::DuplicateConnection, {}});
        if (c.from == from)
            order = std::max(order, c.order + 1);
    }
    const Connection c{from, to, order};
    connections_.push_back(c);
    return c;
}

std::expected<void, GraphError> Graph::insert_connection(Connection c)
{
    for (const NodeId n : {c.from.node, c.to.node})
        if (!nodes_.contains(n))
            return std::unexpected(GraphError{GraphError::Kind::NoNode, n});
    for (const Connection &x : connections_)
        if (x.from == c.from && x.to == c.to)
            return std::unexpected(GraphError{GraphError::Kind::DuplicateConnection, {}});
    connections_.push_back(c);
    return {};
}

std::expected<void, GraphError> Graph::disconnect(PortRef from, PortRef to)
{
    const auto n = std::erase_if(connections_,
                                 [&](const Connection &c) { return c.from == from && c.to == to; });
    if (n == 0)
        return std::unexpected(GraphError{GraphError::Kind::NoConnection, {}});
    return {};
}

std::expected<void, GraphError> Graph::reorder(PortRef from, PortRef to, std::size_t index)
{
    std::vector<PortRef> targets;
    for (const Connection &c : outgoing(from))
        targets.push_back(c.to);
    const auto pos = std::ranges::find(targets, to);
    if (pos == targets.end())
        return std::unexpected(GraphError{GraphError::Kind::NoConnection, {}});
    const PortRef t = *pos;
    targets.erase(pos);
    targets.insert(targets.begin() + static_cast<std::ptrdiff_t>(std::min(index, targets.size())),
                   t);
    for (Connection &c : connections_) {
        if (c.from == from) {
            const auto i = std::ranges::find(targets, c.to);
            c.order = i == targets.end() ? 0 : static_cast<std::uint32_t>(i - targets.begin());
        }
    }
    return {};
}

std::expected<void, GraphError> Graph::set_order(PortRef from, PortRef to, std::uint32_t order)
{
    for (Connection &c : connections_) {
        if (c.from == from && c.to == to) {
            c.order = order;
            return {};
        }
    }
    return std::unexpected(GraphError{GraphError::Kind::NoConnection, {}});
}

std::vector<Connection> Graph::outgoing(PortRef from) const
{
    std::vector<Connection> v;
    for (const Connection &c : connections_)
        if (c.from == from)
            v.push_back(c);
    std::ranges::stable_sort(v, [](const Connection &a, const Connection &b) {
        return std::tie(a.order, a.to) < std::tie(b.order, b.to);
    });
    return v;
}

std::vector<Connection> Graph::sorted_connections() const
{
    std::vector<Connection> v = connections_;
    std::ranges::stable_sort(v, [](const Connection &a, const Connection &b) {
        return std::tie(a.from, a.order, a.to) < std::tie(b.from, b.order, b.to);
    });
    return v;
}

std::vector<Connection>
Graph::retain_connections(const std::function<bool(const Connection &)> &keep)
{
    std::vector<Connection> removed, kept;
    for (const Connection &c : connections_)
        (keep(c) ? kept : removed).push_back(c);
    connections_ = std::move(kept);
    return removed;
}

} // namespace hy
