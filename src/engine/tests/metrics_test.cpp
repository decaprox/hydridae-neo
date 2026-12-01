#include "catch_amalgamated.hpp"
#include "hy/engine/metrics.hpp"

using namespace hy;
using namespace std::chrono;

TEST_CASE("duration_debug matches Rust's Debug of Duration", "[metrics]")
{
    REQUIRE(duration_debug(nanoseconds(0)) == "0ns");
    REQUIRE(duration_debug(nanoseconds(999)) == "999ns");
    REQUIRE(duration_debug(microseconds(50)) == "50\xc2\xb5s");
    REQUIRE(duration_debug(nanoseconds(1500)) == "1.5\xc2\xb5s");
    REQUIRE(duration_debug(milliseconds(1)) == "1ms");
    REQUIRE(duration_debug(nanoseconds(1'234'567)) == "1.234567ms");
    REQUIRE(duration_debug(nanoseconds(1'000'001)) == "1.000001ms");
    REQUIRE(duration_debug(milliseconds(10)) == "10ms");
    REQUIRE(duration_debug(seconds(2)) == "2s");
    REQUIRE(duration_debug(milliseconds(2500)) == "2.5s");
    REQUIRE(duration_debug(nanoseconds(-5)) == "0ns");
}

TEST_CASE("Metrics text is the --stats format", "[metrics]")
{
    Metrics m;
    m.cascades = 3;
    m.deliveries = 10;
    m.aborted_cascades = 1;
    m.max_stack = 4;
    m.lateness.record(microseconds(10));
    m.lateness.record(microseconds(700));
    m.lateness.record(milliseconds(50));
    const std::string expect = "cascades: 3, deliveries: 10, aborted: 1, max stack: 4\n"
                               "timed events: 3, lateness mean 16.903333ms, max 50ms\n"
                               "       0ns ..= 50\xc2\xb5s     1\n"
                               "      50\xc2\xb5s ..= 100\xc2\xb5s    0\n"
                               "     100\xc2\xb5s ..= 500\xc2\xb5s    0\n"
                               "     500\xc2\xb5s ..= 1ms      1\n"
                               "       1ms ..= 5ms      0\n"
                               "       5ms ..= 10ms     0\n"
                               "      10ms ..           1\n";
    REQUIRE(to_string(m) == expect);
}
