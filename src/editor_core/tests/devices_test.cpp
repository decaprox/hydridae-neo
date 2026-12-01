#include "catch_amalgamated.hpp"
#include "hy/editor_core/devices.hpp"

using namespace hy;
using namespace hy::editor;

TEST_CASE("only device nodes are listed, with status and error", "[devices]")
{
    std::vector<NodeDoc> types{NodeDoc("midiin", "midi", ""), NodeDoc("metro", "time", ""),
                               NodeDoc("osc.recv", "osc", "").alias("oscr")};
    protocol::Snapshot snap;
    const auto node = [](std::uint32_t id, const char *ty, const char *text) {
        protocol::NodeView n;
        n.id = NodeId{id};
        n.ty = ty;
        n.text = text;
        return n;
    };
    snap.nodes = {node(1, "metro", "metro 10"), node(2, "midiin", "midiin 0"),
                  node(3, "oscr", "oscr 9000"), node(4, "nosuch", "nosuch")};
    snap.nodes[1].status = "connected";
    snap.nodes[2].error = "bind failed";
    const auto rows = device_rows(snap, types);
    REQUIRE(rows.size() == 2);
    REQUIRE(rows[0] == DeviceRow{NodeId{2}, "midiin 0", "connected", ""});
    REQUIRE(rows[1] == DeviceRow{NodeId{3}, "oscr 9000", "", "bind failed"});
    REQUIRE(device_rows(protocol::Snapshot{}, types).empty());
}

TEST_CASE("directories of the engine's file dialog", "[devices]")
{
    REQUIRE(parent_dir("a/b") == "a");
    REQUIRE(parent_dir("a") == "");
    REQUIRE(parent_dir(".") == "");
    REQUIRE(parent_dir("") == "");
    REQUIRE(join_path("", "x.hyp") == "x.hyp");
    REQUIRE(join_path(".", "x.hyp") == "x.hyp");
    REQUIRE(join_path("a/b", "x.hyp") == "a/b/x.hyp");
}
