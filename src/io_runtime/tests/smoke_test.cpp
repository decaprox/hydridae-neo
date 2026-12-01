#include <string_view>

#include "catch_amalgamated.hpp"

TEST_CASE("hy::io_runtime: the test target is wired to its module", "[smoke]")
{
    REQUIRE(std::string_view{HY_TEST_MODULE} == "io_runtime");
}
