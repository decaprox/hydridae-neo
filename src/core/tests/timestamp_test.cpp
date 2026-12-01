#include <chrono>
#include <limits>

#include "catch_amalgamated.hpp"
#include "hy/core/timestamp.hpp"

using namespace hy;

TEST_CASE("timestamp: add_nanos saturates", "[timestamp]")
{
    constexpr auto max = std::numeric_limits<std::int64_t>::max();
    constexpr auto min = std::numeric_limits<std::int64_t>::min();
    REQUIRE(Timestamp{10}.add_nanos(5) == Timestamp{15});
    REQUIRE(Timestamp{10}.add_nanos(-15) == Timestamp{-5});
    REQUIRE(Timestamp{max - 1}.add_nanos(1) == Timestamp{max});
    REQUIRE(Timestamp{max}.add_nanos(1) == Timestamp{max});
    REQUIRE(Timestamp{max}.add_nanos(max) == Timestamp{max});
    REQUIRE(Timestamp{min}.add_nanos(-1) == Timestamp{min});
    REQUIRE(Timestamp{min + 1}.add_nanos(-1) == Timestamp{min});
    REQUIRE(Timestamp{min}.add_nanos(min) == Timestamp{min});
    REQUIRE(Timestamp{-1}.add_nanos(max) == Timestamp{max - 1});
}

TEST_CASE("timestamp: now is UTC nanoseconds since the Unix epoch and moves forward", "[timestamp]")
{
    const Timestamp a = Timestamp::now();
    const Timestamp b = Timestamp::now();
    // 2020-01-01 .. 2100-01-01 in nanoseconds
    REQUIRE(a.ns_since_epoch > 1'577'836'800'000'000'000);
    REQUIRE(a.ns_since_epoch < 4'102'444'800'000'000'000);
    REQUIRE(b >= a);
    REQUIRE(Timestamp{1} < Timestamp{2});
    REQUIRE(Timestamp{} == Timestamp{0});
}
