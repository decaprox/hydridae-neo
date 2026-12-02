// Snapshot::diff and Snapshot::apply (04-protocol-server §6).
#include <algorithm>
#include <map>

#include "hy/protocol/messages.hpp"

namespace hy::protocol {

std::optional<Diff> Snapshot::diff(const Snapshot &next) const
{
    Diff d;
    d.revision = next.revision;
    if (doc != next.doc)
        d.doc = next.doc;
    // The usual case: the same nodes in the same order (the hub lists them by id), some changed.
    // Pairwise, with no index: this runs for every client on every frame that changed something.
    const bool aligned = nodes.size() == next.nodes.size() &&
                         std::ranges::equal(nodes, next.nodes, {}, &NodeView::id, &NodeView::id) &&
                         std::ranges::adjacent_find(nodes, std::ranges::greater_equal{},
                                                    &NodeView::id) == nodes.end();
    if (aligned) {
        for (std::size_t i = 0; i < nodes.size(); ++i)
            if (!(nodes[i] == next.nodes[i]))
                d.upserted.push_back(next.nodes[i]);
    } else {
        // By id: the first node with an id counts, as with a map built in list order.
        const auto by_id = [](const std::vector<NodeView> &list) {
            std::vector<const NodeView *> v;
            v.reserve(list.size());
            for (const NodeView &n : list)
                v.push_back(&n);
            std::ranges::stable_sort(v, {}, &NodeView::id);
            return v;
        };
        const auto find = [](const std::vector<const NodeView *> &v, NodeId id) {
            const auto it = std::ranges::lower_bound(v, id, {}, &NodeView::id);
            return it != v.end() && (*it)->id == id ? *it : nullptr;
        };
        const std::vector<const NodeView *> old_nodes = by_id(nodes);
        const std::vector<const NodeView *> new_nodes = by_id(next.nodes);
        for (const NodeView &n : next.nodes) {
            const NodeView *old = find(old_nodes, n.id);
            if (!old || !(*old == n))
                d.upserted.push_back(n);
        }
        for (std::size_t i = 0; i < old_nodes.size(); ++i) {
            const NodeId id = old_nodes[i]->id;
            if ((i == 0 || old_nodes[i - 1]->id != id) && !find(new_nodes, id))
                d.removed.push_back(id); // ascending, each id once
        }
    }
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
