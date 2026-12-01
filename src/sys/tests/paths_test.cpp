#include <cstdlib>

#include "catch_amalgamated.hpp"
#include "hy/sys/paths.hpp"

TEST_CASE("hy::sys: split_path_list", "[paths]")
{
    using hy::sys::split_path_list;
    REQUIRE(split_path_list("").empty());
    REQUIRE(split_path_list(":::").empty());
    const auto v = split_path_list("a:b::/c/d:");
    REQUIRE(v.size() == 3);
    REQUIRE(v[0] == "a");
    REQUIRE(v[1] == "b");
    REQUIRE(v[2] == "/c/d");
}

TEST_CASE("hy::sys: config_dir follows XDG_CONFIG_HOME only when absolute", "[paths]")
{
    ::setenv("HOME", "/home/u", 1);
    ::setenv("XDG_CONFIG_HOME", "/x/cfg", 1);
    REQUIRE(hy::sys::config_dir() == "/x/cfg/hydridae");
    ::setenv("XDG_CONFIG_HOME", "rel/cfg", 1);
    REQUIRE(hy::sys::config_dir() == "/home/u/.config/hydridae");
    ::setenv("XDG_CONFIG_HOME", "", 1);
    REQUIRE(hy::sys::config_dir() == "/home/u/.config/hydridae");
    ::unsetenv("XDG_CONFIG_HOME");
    REQUIRE(hy::sys::config_dir() == "/home/u/.config/hydridae");
    ::unsetenv("HOME");
    REQUIRE(hy::sys::config_dir().empty());
    REQUIRE_FALSE(hy::sys::home_dir().has_value());
}
