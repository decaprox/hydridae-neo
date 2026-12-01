#include <chrono>
#include <limits>

#include "catch_amalgamated.hpp"
#include "hy/engine/metrics.hpp"
#include "hy/engine/time.hpp"

using namespace hy;
using namespace std::chrono;

TEST_CASE("time: construction and conversion", "[time]")
{
    REQUIRE(Time::zero().ns == 0);
    REQUIRE(Time::from_millis(3).ns == 3'000'000);
    REQUIRE(Time::from_duration(microseconds(5)).ns == 5'000);
    REQUIRE(Time::from_duration(nanoseconds(-5)).ns == 0);
    REQUIRE(Time::from_millis(1500).as_millis_f64() == 1500.0);
    REQUIRE(Time{2'500'000}.as_millis_f64() == 2.5);
}

TEST_CASE("time: arithmetic saturates", "[time]")
{
    constexpr auto big = std::numeric_limits<std::uint64_t>::max();
    REQUIRE(Time::from_millis(big).ns == big);
    REQUIRE(Time::from_millis(big / 1'000'000).ns == (big / 1'000'000) * 1'000'000);
    REQUIRE((Time{10} + nanoseconds(5)).ns == 15);
    REQUIRE((Time{10} + nanoseconds(-5)).ns == 10); // negative counts as zero
    REQUIRE((Time{big - 1} + nanoseconds(5)).ns == big);
    REQUIRE((Time::max() + hours(1)).ns == big);
    REQUIRE(Time{10} - Time{4} == nanoseconds(6));
    REQUIRE(Time{4} - Time{10} == nanoseconds(0));
    REQUIRE(Time{big} - Time{0} == nanoseconds(std::numeric_limits<std::int64_t>::max()));
    REQUIRE(Time{4}.saturating_sub(Time{10}) == nanoseconds(0));
}

TEST_CASE("time: ordering", "[time]")
{
    REQUIRE(Time{1} < Time{2});
    REQUIRE(Time{2} == Time{2});
    REQUIRE(std::max(Time{3}, Time{7}) == Time{7});
    REQUIRE(Time{} == Time::zero());
}

TEST_CASE("time: Display is milliseconds with three decimals", "[time]")
{
    REQUIRE(to_string(Time{0}) == "0.000ms");
    REQUIRE(to_string(Time{1'500'000}) == "1.500ms");
    REQUIRE(to_string(Time::from_millis(250)) == "250.000ms");
    REQUIRE(to_string(Time{1234}) == "0.001ms");
}

TEST_CASE("time: millis() turns a node argument into a duration", "[time]")
{
    REQUIRE(millis(100.0) == milliseconds(100));
    REQUIRE(millis(0.5) == microseconds(500));
    REQUIRE(millis(0.001) == microseconds(1));
    REQUIRE(millis(0.0) == nanoseconds(0));
    REQUIRE(millis(-5.0) == nanoseconds(0));
    REQUIRE(millis(std::numeric_limits<double>::quiet_NaN()) == nanoseconds(0));
    REQUIRE(millis(std::numeric_limits<double>::infinity()) == nanoseconds(0));
    REQUIRE(millis(-std::numeric_limits<double>::infinity()) == nanoseconds(0));
    REQUIRE(millis(1e300).count() == std::numeric_limits<std::int64_t>::max());
    // Rounded to the nearest nanosecond
    REQUIRE(millis(0.0000014) == nanoseconds(1));
    REQUIRE(millis(0.0000016) == nanoseconds(2));
}

TEST_CASE("jitter: buckets, max and mean", "[metrics]")
{
    Jitter j;
    REQUIRE(j.mean() == nanoseconds(0));
    j.record(microseconds(10));
    j.record(microseconds(700));
    j.record(milliseconds(50));
    REQUIRE(j.buckets == std::array<std::uint64_t, 7>{1, 0, 0, 1, 0, 0, 1});
    REQUIRE(j.max == milliseconds(50));
    REQUIRE(j.count == 3);
    REQUIRE(j.total == microseconds(10) + microseconds(700) + milliseconds(50));
    REQUIRE(j.mean() == j.total / 3);
}

TEST_CASE("jitter: bucket edges are inclusive", "[metrics]")
{
    Jitter j;
    j.record(microseconds(50));        // <= 50 us: bucket 0
    j.record(nanoseconds(50'001));     // bucket 1
    j.record(milliseconds(10));        // <= 10 ms: bucket 5
    j.record(nanoseconds(10'000'001)); // open-ended
    j.record(nanoseconds(0));
    REQUIRE(j.buckets == std::array<std::uint64_t, 7>{2, 1, 0, 0, 0, 1, 1});
}
