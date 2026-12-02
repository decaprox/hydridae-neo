// Skipping a test that needs a program or a device the machine lacks (07 §7): the reason goes to
// the output as `SKIP: <reason>`, so that CI never turns green silently; scripts/ci/no_skips.sh
// fails the CI job if any such line appears.
#pragma once

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>

#include "catch_amalgamated.hpp"

namespace hy::testing {

/// The full path of `name` in PATH, if it is there and executable.
inline std::optional<std::filesystem::path> find_program(std::string_view name)
{
    const char *path = std::getenv("PATH");
    if (!path)
        return std::nullopt;
    std::string_view rest(path);
    while (!rest.empty()) {
        const auto colon = rest.find(':');
        const std::filesystem::path dir(rest.substr(0, colon));
        const auto candidate = dir / name;
        if (!dir.empty() && ::access(candidate.c_str(), X_OK) == 0)
            return candidate;
        if (colon == std::string_view::npos)
            break;
        rest.remove_prefix(colon + 1);
    }
    return std::nullopt;
}

} // namespace hy::testing

/// Skips the current test case with a reason printed as `SKIP: <reason>`.
#define HY_SKIP(reason)                                                                            \
    do {                                                                                           \
        std::cout << "SKIP: " << (reason) << std::endl;                                            \
        SKIP(reason);                                                                              \
    } while (false)

/// HY_SKIP unless `program` is in PATH; yields its path.
#define HY_REQUIRE_PROGRAM(var, program)                                                           \
    const auto var##_found = ::hy::testing::find_program(program);                                 \
    if (!var##_found)                                                                              \
        HY_SKIP(std::string(program) + " not found");                                              \
    const std::filesystem::path var = *var##_found
