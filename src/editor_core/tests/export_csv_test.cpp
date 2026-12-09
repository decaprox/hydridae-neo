// A chart's data as CSV (X-37): with timestamps a row per moment, without only the values.
#include <cstdlib>
#include <ctime>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/export_csv.hpp"

using namespace hy;
using namespace hy::editor;

namespace {

Value series(std::vector<double> t, std::vector<double> v)
{
    return Value::list(
        {Value::array(Array::f64(std::move(t))), Value::array(Array::f64(std::move(v)))});
}

} // namespace

TEST_CASE("a chart's data goes to CSV with or without timestamps", "[export]")
{
    ::setenv("TZ", "UTC", 1);
    ::tzset();
    const Value data =
        Value::list({series({1.0, 1.5, 2.0}, {10, 11, 12}), series({1.5, 3.0}, {0.25, -1})});
    REQUIRE(chart_csv(data, std::nullopt) == "series 0,series 1\n"
                                             "10,0.25\n"
                                             "11,-1\n"
                                             "12,0\n");
    // logical 0 is 2026-12-04T10:00:00Z
    const std::int64_t base = 1796378400LL * 1'000'000'000;
    REQUIRE(chart_csv(data, base) == "timestamp,t,series 0,series 1\n"
                                     "2026-12-04T10:00:01.000+00:00,0,10,0\n"
                                     "2026-12-04T10:00:01.500+00:00,0.5,11,0.25\n"
                                     "2026-12-04T10:00:02.000+00:00,1,12,0\n"
                                     "2026-12-04T10:00:03.000+00:00,2,0,-1\n");
    REQUIRE(chart_csv(Value::list({}), std::nullopt) == "\n");
}
