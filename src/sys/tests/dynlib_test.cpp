#include "hy/sys/dynlib.hpp"

#include "catch_amalgamated.hpp"

using hy::sys::DynLib;

TEST_CASE("DynLib opens a library and finds its symbols", "[dynlib]")
{
    auto libc = DynLib::open("libc.so.6");
    REQUIRE(libc.has_value());
    REQUIRE(libc->symbol("malloc") != nullptr);
    REQUIRE(libc->symbol("no_such_symbol_hydridae") == nullptr);
    DynLib moved = std::move(*libc);
    REQUIRE(moved.symbol("malloc") != nullptr);
}

TEST_CASE("DynLib reports why a library cannot be opened", "[dynlib]")
{
    auto missing = DynLib::open("/nonexistent/libnothing.so");
    REQUIRE(!missing.has_value());
    REQUIRE(missing.error().find("/nonexistent/libnothing.so") != std::string::npos);
}
