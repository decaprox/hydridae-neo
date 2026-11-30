# Tests of the build tooling: scripts/ and the CMake rules. Module tests live next to their
# modules (src/<module>/tests/); golden traces and the corpus arrive as tests/conformance/.
# These tests carry no label: CI job 8 (`qt-modules`) runs the script itself.
find_program(HY_PYTHON NAMES python3 python)

if(NOT HY_PYTHON)
  message(STATUS "tools tests skipped: python3 not found")
  return()
endif()

# `-I`: isolated mode, so nothing next to the script or in the user's site-packages is imported.
set(_hy_python ${HY_PYTHON} -I)

# The repository's own CMake files use only whitelisted Qt modules (01-architecture §4).
add_test(NAME tools.check_qt_modules
  COMMAND ${_hy_python} "${PROJECT_SOURCE_DIR}/scripts/check_qt_modules.py" "${PROJECT_SOURCE_DIR}")

# The script fails on a forbidden Qt module (the check of the check).
add_test(NAME tools.check_qt_modules.selftest
  COMMAND ${_hy_python} "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_check_qt_modules.py")

# The dependency rules of 01 §3 (cmake/HyRules.cmake) fail on a Qt leak, an upward dependency,
# a module missing from the table and a module without a test.
add_test(NAME tools.module_rules.selftest
  COMMAND ${_hy_python} "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_module_rules.py")
set_tests_properties(tools.module_rules.selftest PROPERTIES
  ENVIRONMENT "HY_CMAKE_COMMAND=${CMAKE_COMMAND}")

# The performance baseline of the Rust oracle (tests/perf/baseline.json, card M0-04) names its
# commit and machine and has an entry for every benchmark of 08 §7; the check fails on a broken file.
add_test(NAME tools.perf_baseline
  COMMAND ${_hy_python} "${PROJECT_SOURCE_DIR}/tests/perf/check_baseline.py")
add_test(NAME tools.perf_baseline.selftest
  COMMAND ${_hy_python} "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_check_baseline.py")
