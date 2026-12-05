cmake_minimum_required(VERSION 3.25)

project(hydridae
  VERSION 0.1.0
  DESCRIPTION "Hydridae: patch-based dataflow engine and editor (C++23 / Qt 6)"
  LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "In-source builds are not supported: use `cmake --preset dev`.")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

include(HyBuildFlags)   # hy_warnings, HY_SANITIZE, HY_COVERAGE
include(HyFeatures)     # HY_QT, HY_WITH_*, hy_feature()
include(HyModule)       # hy_add_module()

include(CTest)          # BUILD_TESTING, enable_testing()
include(HyTest)         # hy_add_test(), hy_add_qt_test(), CTest labels
include(HyRules)        # hy_check_module_rules()

add_subdirectory(third_party)
add_subdirectory(src)
include(HyPackaging)    # install rules, the .deb (CPack)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

hy_print_feature_summary()
