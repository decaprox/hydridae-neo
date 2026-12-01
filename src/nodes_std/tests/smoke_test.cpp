#include <string_view>

#include "catch_amalgamated.hpp"

TEST_CASE("hy::nodes_std: the test target is wired to its module", "[smoke]")
{
    REQUIRE(std::string_view{HY_TEST_MODULE} == "nodes_std");
}
