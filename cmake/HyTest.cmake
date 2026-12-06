# Test harness (08-testing-conformance §1-2).
#
# hy_add_test(<module>
#     SOURCES <file>...          # relative to the calling directory, usually tests/*.cpp
#     LABELS <label>...          # at least one, from HY_TEST_LABELS
#     [NAME <name>]              # default "tests"; CTest name is <module>.<name>
#     [DEPS <target>...]         # more libraries than hy::<module>
#     [TIMEOUT <seconds>])
#   A Catch2 test executable linked with hy::<module>. Catch2's own main() comes with
#   third_party::catch2.
#
# hy_add_qt_test(...)            # same arguments; QtTest instead of Catch2 (QTEST_*MAIN in the
#                                # source, AUTOMOC on, QT_QPA_PLATFORM=offscreen). A no-op with a
#                                # status message when Qt Test is not available.
#
# Both define HY_TEST_MODULE="<module>" for the test source. Every module that exists in the
# build must have a test: hy_check_module_rules() (HyRules.cmake) reads HY_MODULES_TESTED.
include_guard(GLOBAL)

# 08 §1 p.5: the only labels CTest knows. `core` and `concurrency` are what CI selects (01 §9):
#   core         the module builds and passes without Qt and without devices (job 3, `core-only`)
#   concurrency  what the ThreadSanitizer job runs (job 2, `tsan`)
set(HY_TEST_LABELS
  core engine nodes proto hub server editor python devices concurrency conformance perf)
set(HY_TEST_DEFAULT_TIMEOUT 120)

set(HY_QTTEST_ACTIVE OFF)
if(BUILD_TESTING AND HY_QT_ACTIVE)
  find_package(Qt6 ${HY_QT_MIN_VERSION} QUIET COMPONENTS Test GLOBAL)
  if(Qt6Test_FOUND)
    set(HY_QTTEST_ACTIVE ON)
    set_property(GLOBAL APPEND PROPERTY HY_FEATURE_SUMMARY "QtTest: enabled")
  else()
    set_property(GLOBAL APPEND PROPERTY HY_FEATURE_SUMMARY
      "QtTest: disabled: Qt6 Test not found, QtTest tests are skipped")
  endif()
endif()

# _hy_add_test_impl(<module> <kind: catch2|qt> <hy_add_test arguments>...)
function(_hy_add_test_impl module kind)
  if(NOT BUILD_TESTING)
    return()
  endif()
  cmake_parse_arguments(PARSE_ARGV 2 T "" "NAME;TIMEOUT" "SOURCES;DEPS;LABELS")

  if(NOT TARGET hy::${module})
    message(FATAL_ERROR "hy_add_test(${module}): no module '${module}' (hy_add_module comes first).")
  endif()
  if(NOT T_SOURCES)
    message(FATAL_ERROR "hy_add_test(${module}): SOURCES is required.")
  endif()
  if(NOT T_LABELS)
    message(FATAL_ERROR "hy_add_test(${module}): LABELS is required (one of: ${HY_TEST_LABELS}).")
  endif()
  foreach(label IN LISTS T_LABELS)
    if(NOT label IN_LIST HY_TEST_LABELS)
      message(FATAL_ERROR
        "hy_add_test(${module}): unknown label '${label}' (08 §1 p.5: ${HY_TEST_LABELS}).")
    endif()
  endforeach()
  if(NOT T_NAME)
    set(T_NAME tests)
  endif()
  if(NOT T_TIMEOUT)
    set(T_TIMEOUT ${HY_TEST_DEFAULT_TIMEOUT})
  endif()

  set(target "hy_${module}_${T_NAME}")
  add_executable(${target} ${T_SOURCES})
  target_link_libraries(${target} PRIVATE hy::${module} ${T_DEPS} hy_warnings)
  target_compile_definitions(${target} PRIVATE HY_TEST_MODULE="${module}")
  set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")

  if(kind STREQUAL "qt")
    target_link_libraries(${target} PRIVATE Qt6::Test)
    set_target_properties(${target} PROPERTIES AUTOMOC ON)
    # Qt before 6.9: QTRY_* turns a std::chrono count (long) into int inside the macro itself,
    # which -Werror=conversion refuses (Debian trixie / Raspberry Pi OS have Qt 6.8)
    if(Qt6Test_VERSION VERSION_LESS 6.9 AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${target} PRIVATE -Wno-error=conversion)
    endif()
  else()
    target_link_libraries(${target} PRIVATE third_party::catch2)
    # HY_SKIP (07 §7): tests/support/hy_test_skip.hpp
    target_include_directories(${target} PRIVATE "${CMAKE_SOURCE_DIR}/tests/support")
  endif()

  add_test(NAME ${module}.${T_NAME} COMMAND ${target})
  set_tests_properties(${module}.${T_NAME} PROPERTIES LABELS "${T_LABELS}" TIMEOUT ${T_TIMEOUT})
  if(NOT kind STREQUAL "qt")
    # Catch2 returns 4 when every test case was skipped: CTest shows it as skipped, not passed.
    set_tests_properties(${module}.${T_NAME} PROPERTIES SKIP_RETURN_CODE 4)
  endif()
  if(kind STREQUAL "qt")
    set_property(TEST ${module}.${T_NAME} APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()
  set_property(GLOBAL APPEND PROPERTY HY_MODULES_TESTED "${module}")
endfunction()

function(hy_add_test module)
  _hy_add_test_impl(${module} catch2 ${ARGN})
endfunction()

function(hy_add_qt_test module)
  if(NOT BUILD_TESTING)
    return()
  endif()
  if(NOT HY_QTTEST_ACTIVE)
    message(STATUS "QtTest tests of module '${module}' skipped: Qt Test is not available")
    return()
  endif()
  _hy_add_test_impl(${module} qt ${ARGN})
endfunction()
