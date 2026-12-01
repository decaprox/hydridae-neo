// Snapshot::diff and Snapshot::apply (04-protocol-server §6).
#include <algorithm>
#include <map>

#include "hy/protocol/messages.hpp"

namespace hy::protocol {

std::optional<Diff> Snapshot::diff(const Snapshot &next) const
{
    std::map<NodeId, const NodeView *> old_nodes;
    for (const NodeView &n : nodes)
        old_nodes.emplace(n.id, &n);
    std::map<NodeId, const NodeView *> new_ids;
    for (const NodeView &n : next.nodes)
        new_ids.emplace(n.id, &n);

    Diff d;
    d.revision = next.revision;
    if (doc != next.doc)
        d.doc = next.doc;
    for (const NodeView &n : next.nodes) {
        const auto it = old_nodes.find(n.id);
        if (it == old_nodes.end() || !(*it->second == n))
            d.upserted.push_back(n);
    }
    for (const auto &[id, n] : old_nodes)
        if (!new_ids.contains(id))
            d.removed.push_back(id);
    if (connections != next.connections)
        d.connections = next.connections;
    if (d.is_empty())
        return std::nullopt;
    return d;
}

void Snapshot::apply(Diff d)
{
    revision = d.revision;
    if (d.doc)
        doc = std::move(*d.doc);
    std::erase_if(nodes,
                  [&d](const NodeView &n) { return std::ranges::contains(d.removed, n.id); });
    for (NodeView &n : d.upserted) {
        const auto slot =
            std::ranges::find_if(nodes, [&n](const NodeView &x) { return x.id == n.id; });
        if (slot != nodes.end())
            *slot = std::move(n);
        else
            nodes.push_back(std::move(n));
    }
    std::ranges::stable_sort(nodes, {}, &NodeView::id);
    if (d.connections)
        connections = std::move(*d.connections);
}

const NodeView *Snapshot::node(NodeId id) const noexcept
{
    const auto it = std::ranges::find_if(nodes, [id](const NodeView &n) { return n.id == id; });
    return it == nodes.end() ? nullptr : &*it;
}

} // namespace hy::protocol
