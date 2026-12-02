#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/engine/id_map.hpp"

using namespace hy;

TEST_CASE("id_map: low, hidden and sparse ids")
{
    DenseIdMap<int> m;
    const NodeId low{3}, hidden{0x8000'0005}, sparse{4'000'000'000u}, sparse_low{5'000'000};
    REQUIRE(m.empty());
    m.put(low, 1);
    m.put(hidden, 2);
    m.put(sparse, 3);
    m.put(sparse_low, 4);
    REQUIRE(m.size() == 4);
    REQUIRE(*m.find(low) == 1);
    REQUIRE(*m.find(hidden) == 2);
    REQUIRE(*m.find(sparse) == 3);
    REQUIRE(*m.find(sparse_low) == 4);
    REQUIRE(m.find(NodeId{2}) == nullptr);
    REQUIRE(m.find(NodeId{0x8000'0000}) == nullptr);
    REQUIRE_FALSE(m.contains(NodeId{999}));

    m.put(low, 10); // replace keeps one entry
    REQUIRE(m.size() == 4);
    REQUIRE(*m.find(low) == 10);

    std::vector<std::uint32_t> order;
    m.for_each([&order](NodeId id, int &) { order.push_back(id.v); });
    REQUIRE(order == std::vector<std::uint32_t>{3, 5'000'000, 0x8000'0005, 4'000'000'000u});

    REQUIRE(*m.take(sparse) == 3);
    REQUIRE(m.take(sparse) == nullptr);
    REQUIRE(*m.take(low) == 10);
    REQUIRE(m.size() == 2);
    REQUIRE(m.find(low) == nullptr);
    m.clear();
    REQUIRE(m.empty());
    REQUIRE(m.find(hidden) == nullptr);
}

TEST_CASE("id_map: a reference survives other ids coming and going")
{
    DenseIdMap<int> m;
    int &first = m.put(NodeId{1}, 7);
    for (std::uint32_t i = 2; i < 5000; ++i)
        m.put(NodeId{i}, static_cast<int>(i)); // the index grows many times
    for (std::uint32_t i = 2; i < 5000; i += 2)
        (void)m.take(NodeId{i});
    REQUIRE(first == 7);
    REQUIRE(m.find(NodeId{1}) == &first);
}
