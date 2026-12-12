// A patch file open for reference (06-editor §2, owner 2026-12-12): a Transport with no engine
// behind it. It answers a Session from the file itself: the Welcome with the patch, its subpatches
// (EnterSub, ExitSub) and Copy, so the patch view shows it and the user copies from it into the
// patch the engine runs. Nothing runs; every other request is refused.
#pragma once

#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "hy/client/session.hpp"
#include "hy/core/patch.hpp"

namespace hy::client {

/// What only an engine knows about a node and a file does not say: its ports and its widget kind.
struct NodeHints
{
    struct Known
    {
        Ports ports;
        std::optional<std::string> widget;
    };
    /// By box text: what the engine said about a node with that text (a running session's
    /// snapshot gives it).
    std::map<std::string, Known, std::less<>> by_text;
    /// The node types drawn as widgets (`editor::widget_order()`).
    std::set<std::string, std::less<>> widget_kinds;
    /// Learns the nodes of a snapshot.
    void learn(const protocol::Snapshot &s);
};

class ReferenceTransport : public Transport
{
public:
    /// `path` and `name` are shown as the document's; `types` are the engine's (for the
    /// inspector's help and the palette's names).
    ReferenceTransport(Patch patch, std::string path, std::vector<NodeDoc> types,
                       NodeHints hints = {});

    void send(protocol::ClientMsg msg) override;
    std::optional<NetEvent> poll() override;

    static constexpr std::string_view refusal = "read-only: a patch open for reference";

    /// The snapshot of the open graph (the subpatches in `scope_`), as a session gets it.
    protocol::Snapshot snapshot() const;

private:
    const Graph *graph() const;
    protocol::NodeView view(const NodeDef &d, const Graph &g) const;

    Patch patch_;
    std::string path_;
    NodeHints hints_;
    std::vector<NodeId> scope_;
    std::uint64_t revision_ = 1;
    std::deque<protocol::ServerMsg> out_;
};

} // namespace hy::client
