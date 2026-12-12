// A patch open for reference: a Session over a ReferenceTransport shows the file, enters its
// subpatches, copies from it, refuses edits, and the fragment pastes into a patch an engine runs.
#include <algorithm>
#include <fstream>
#include <sstream>

#include "catch_amalgamated.hpp"
#include "hy/client/reference.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::client;
using namespace hy::protocol;

namespace {

std::string read(const std::string &path)
{
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// metro → counter, and a subpatch `p calc` with an inlet, `+ 1` and an outlet, wired to the
/// counter.
Patch sample()
{
    Graph sub;
    const NodeId in = sub.add_node(NodeDef("inlet"));
    const NodeId add = sub.add_node(NodeDef("+", {Value::from(1)}));
    const NodeId out = sub.add_node(NodeDef("outlet"));
    (void)sub.connect(PortRef{in, 0}, PortRef{add, 0});
    (void)sub.connect(PortRef{add, 0}, PortRef{out, 0});
    Patch p;
    p.meta.name = "sample";
    const NodeId metro = p.graph.add_node(NodeDef("metro", {Value::from(100)}));
    const NodeId counter = p.graph.add_node(NodeDef("counter"));
    NodeDef calc("p", {Value::symbol("calc")});
    calc.sub = std::make_shared<const Graph>(std::move(sub));
    const NodeId pc = p.graph.add_node(std::move(calc));
    (void)p.graph.connect(PortRef{metro, 0}, PortRef{counter, 0});
    (void)p.graph.connect(PortRef{counter, 0}, PortRef{pc, 0});
    return p;
}

const NodeView *by_type(const Session &s, std::string_view ty)
{
    const auto it =
        std::ranges::find_if(s.snapshot.nodes, [&](const NodeView &n) { return n.ty == ty; });
    return it == s.snapshot.nodes.end() ? nullptr : &*it;
}

} // namespace

TEST_CASE("a patch open for reference shows, enters subpatches and copies", "[client]")
{
    NodeHints hints;
    NodeView counter_known;
    counter_known.text = "counter";
    counter_known.ports = Ports()
                              .hot("in", PortType::Any)
                              .cold("reset", PortType::Any)
                              .outlet("out", PortType::Number);
    hints.by_text.emplace("counter", NodeHints::Known{counter_known.ports, std::nullopt});
    hints.widget_kinds.insert("slider");

    ReferenceTransport t(sample(), "/somewhere/sample.hyp", {}, hints);
    Session s(t, "reference");
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.welcomed);
    REQUIRE_FALSE(s.can_edit());
    REQUIRE(s.snapshot.doc.name == "sample");
    REQUIRE(s.snapshot.doc.path == "/somewhere/sample.hyp");
    REQUIRE(s.snapshot.nodes.size() == 3);
    // ports: the engine's for a known text, else what the connections and the subpatch say
    REQUIRE(by_type(s, "counter")->ports.inlets.size() == 2);
    REQUIRE(by_type(s, "metro")->ports.outlets.size() == 1);
    REQUIRE(by_type(s, "p")->ports.inlets.size() == 1);
    REQUIRE(by_type(s, "p")->ports.outlets.size() == 1);

    // edits are refused
    s.req(req::CreateNode{"bang", {0, 0}});
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.status.has_value());
    REQUIRE(s.status->first.find(ReferenceTransport::refusal) != std::string::npos);
    REQUIRE(s.snapshot.nodes.size() == 3);

    // into the subpatch and out
    const NodeId pc = by_type(s, "p")->id;
    s.req(req::EnterSub{pc});
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.snapshot.scope.size() == 1);
    REQUIRE(s.snapshot.scope[0].name == "calc");
    REQUIRE(s.snapshot.nodes.size() == 3);
    REQUIRE(by_type(s, "+") != nullptr);
    s.req(req::ExitSub{});
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.snapshot.scope.empty());

    // copy: the nodes and the connection between them
    const NodeId metro = by_type(s, "metro")->id;
    const NodeId counter = by_type(s, "counter")->id;
    s.request(req::Copy{{metro, counter}}, Pending{Pending::Kind::Clipboard});
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.clipboard_serial == 1);
    REQUIRE(s.clipboard.has_value());
    const auto frag = Patch::from_json_str(*s.clipboard);
    REQUIRE(frag.has_value());
    REQUIRE(frag->graph.nodes().size() == 2);
    REQUIRE(frag->graph.connections().size() == 1);

    // ... and it pastes into the patch an engine runs
    Engine engine{nodes_std::make_registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
    testing::LoopbackTransport lt(hub, engine, 1, Role::Editor);
    Session live(lt, "loop");
    REQUIRE_FALSE(live.poll().has_value());
    live.req(req::Paste{*s.clipboard, {0, 0}});
    REQUIRE_FALSE(live.poll().has_value());
    REQUIRE(live.snapshot.nodes.size() == 2);
    REQUIRE(live.snapshot.connections.size() == 1);
}

TEST_CASE("an example patch opens for reference", "[client]")
{
    const std::string text = read(HY_SOURCE_DIR "/examples/language.hyp");
    auto patch = Patch::from_json_str(text);
    REQUIRE(patch.has_value());
    const std::size_t n = std::ranges::count_if(
        patch->graph.nodes(), [](const auto &kv) { return !kv.second.ty.starts_with("__"); });
    ReferenceTransport t(std::move(*patch), "examples/language.hyp", {});
    Session s(t, "reference");
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.snapshot.nodes.size() == n);
    // copying everything gives a patch that reads back
    std::vector<NodeId> all;
    for (const NodeView &v : s.snapshot.nodes)
        all.push_back(v.id);
    s.request(req::Copy{all}, Pending{Pending::Kind::Clipboard});
    REQUIRE_FALSE(s.poll().has_value());
    REQUIRE(s.clipboard.has_value());
    REQUIRE(Patch::from_json_str(*s.clipboard).has_value());
}
