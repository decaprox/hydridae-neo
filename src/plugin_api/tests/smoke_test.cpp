#include <string_view>

#include "catch_amalgamated.hpp"

TEST_CASE("hy::plugin_api: the test target is wired to its module", "[smoke]")
{
    REQUIRE(std::string_view{HY_TEST_MODULE} == "plugin_api");
}
