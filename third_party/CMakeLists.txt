# Vendored code (01-architecture §5). Versions and hashes: VERSIONS.md, SHA256SUMS.
#
# Rules for everything in here:
#  - never link hy_warnings: we do not fix upstream warnings and do not build with -Werror here;
#  - include directories are SYSTEM, so the headers stay quiet inside our own -Werror code.

# JSON parsing only (02-core §4):    #include <nlohmann/json.hpp>
add_library(hy_3p_nlohmann_json INTERFACE)
target_include_directories(hy_3p_nlohmann_json SYSTEM INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/nlohmann_json/include")
add_library(third_party::nlohmann_json ALIAS hy_3p_nlohmann_json)

# TOML (hylib.toml):                 #include <toml.hpp>
add_library(hy_3p_tomlplusplus INTERFACE)
target_include_directories(hy_3p_tomlplusplus SYSTEM INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/tomlplusplus")
add_library(third_party::tomlplusplus ALIAS hy_3p_tomlplusplus)

# FFT, header-only (nodes_std):       #include "pocketfft_hdronly.h"
add_library(hy_3p_pocketfft INTERFACE)
target_include_directories(hy_3p_pocketfft SYSTEM INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/pocketfft")
add_library(third_party::pocketfft ALIAS hy_3p_pocketfft)

# Catch2 v3, amalgamated build:       #include "catch_amalgamated.hpp"
# The library carries Catch2's own main(); define CATCH_AMALGAMATED_CUSTOM_MAIN for a custom one.
# EXCLUDE_FROM_ALL: compiled (slowly) only when some test target links it.
add_library(hy_3p_catch2 STATIC EXCLUDE_FROM_ALL catch2/catch_amalgamated.cpp)
target_include_directories(hy_3p_catch2 SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/catch2")
add_library(third_party::catch2 ALIAS hy_3p_catch2)
