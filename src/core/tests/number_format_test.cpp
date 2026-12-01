// Runs every row of docs/qt-rewrite/vectors/number-format.txt (02-core §3).
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/core/number_format.hpp"

namespace {

std::vector<std::string> split_cols(const std::string &line)
{
    std::vector<std::string> cols;
    std::size_t pos = 0;
    while (true) {
        const auto n = line.find(" | ", pos);
        if (n == std::string::npos) {
            cols.push_back(line.substr(pos));
            return cols;
        }
        cols.push_back(line.substr(pos, n - pos));
        pos = n + 3;
    }
}

template <class F>
F parse(const std::string &s)
{
    F v{};
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    REQUIRE(r.ec == std::errc());
    return v;
}

enum class Section { None, F64, F32, F32AsF64, F64Json };

} // namespace

TEST_CASE("number-format.txt: all vectors pass", "[number_format][vectors]")
{
    std::ifstream in(std::string(HY_VECTORS_DIR) + "/number-format.txt");
    REQUIRE(in.good());
    Section sec = Section::None;
    int rows = 0;
    int as_f64_left = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty())
            continue;
        if (line.rfind("# f64:", 0) == 0) {
            sec = Section::F64;
            continue;
        }
        // The header "f32 as f64" covers only its first three rows (1e-1, 5e-1, 4e1); the rows
        // after them go on with the f32 json table without a new header.
        if (line.rfind("# f32 as f64", 0) == 0) {
            sec = Section::F32AsF64;
            as_f64_left = 3;
            continue;
        }
        if (line.rfind("# f32:", 0) == 0) {
            sec = Section::F32;
            continue;
        }
        if (line.rfind("-- f64", 0) == 0) {
            sec = Section::F64Json;
            continue;
        }
        if (line[0] == '#' || line.rfind("--", 0) == 0)
            FAIL("unknown section line: " << line);
        const auto c = split_cols(line);
        INFO("row: " << line);
        ++rows;
        if (sec == Section::F32AsF64 && as_f64_left-- == 0)
            sec = Section::F32;
        switch (sec) {
        case Section::F64: {
            REQUIRE(c.size() == 4);
            const double x = parse<double>(c[0]);
            CHECK(hy::fmt_debug(x) == c[1]);
            CHECK(hy::fmt_display(x) == c[2]);
            CHECK(hy::fmt_json(x).value() == c[3]);
            break;
        }
        case Section::F64Json: {
            REQUIRE(c.size() == 2);
            CHECK(hy::fmt_json(parse<double>(c[0])).value() == c[1]);
            break;
        }
        case Section::F32: {
            REQUIRE(c.size() == 2);
            CHECK(hy::fmt_json(parse<float>(c[0])).value() == c[1]);
            break;
        }
        case Section::F32AsF64: {
            REQUIRE(c.size() == 2);
            CHECK(hy::fmt_debug(static_cast<double>(parse<float>(c[0]))) == c[1]);
            break;
        }
        case Section::None:
            FAIL("row before any section");
        }
    }
    CHECK(rows > 70);
}

TEST_CASE("number formats: non-finite and signed zero", "[number_format]")
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(hy::fmt_debug(nan) == "NaN");
    CHECK(hy::fmt_debug(inf) == "inf");
    CHECK(hy::fmt_debug(-inf) == "-inf");
    CHECK(hy::fmt_display(nan) == "NaN");
    CHECK(hy::fmt_display(-inf) == "-inf");
    CHECK(hy::fmt_debug(-0.0) == "-0.0");
    CHECK(hy::fmt_display(-0.0) == "-0");
    // A patch cannot store these (02 §3).
    CHECK_FALSE(hy::fmt_json(nan).has_value());
    CHECK_FALSE(hy::fmt_json(inf).has_value());
    CHECK_FALSE(hy::fmt_json(-inf).has_value());
    CHECK_FALSE(hy::fmt_json(std::numeric_limits<float>::quiet_NaN()).has_value());
    CHECK_FALSE(hy::fmt_json(std::numeric_limits<float>::infinity()).has_value());
}

TEST_CASE("number formats: f32 patch coordinates", "[number_format]")
{
    CHECK(hy::fmt_json(16777217.0f).value() == "16777216.0"); // 16777217 is not representable
    CHECK(hy::fmt_json(0.1f).value() == "0.1");
    CHECK(hy::fmt_json(1e-5f).value() == "0.00001");
    CHECK(hy::fmt_json(3.4e38f).value() == "3.4e+38");
}
