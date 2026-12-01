#include <string_view>

#include "catch_amalgamated.hpp"

TEST_CASE("hy::editor_widgets: the test target is wired to its module", "[smoke]")
{
    REQUIRE(std::string_view{HY_TEST_MODULE} == "editor_widgets");
}
