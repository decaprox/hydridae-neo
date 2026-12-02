# hy::plugin_api: hy_plugin.h (C ABI v2, ADR-0014), HyValue <-> Value, the loader and the C++ SDK.
if(NOT HY_ENABLE_PLUGINS)
  return()
endif()
hy_add_module(plugin_api SOURCES host.cpp DEPS engine sys)

# What a plugin builds against: hy_plugin.h and the header-only SDK, over its own copy of the
# core: position independent, and with a symbol table that is freed when the plugin is unloaded
# (HY_CORE_IN_PLUGIN).
get_target_property(_hy_core_sources hy_core SOURCES)
get_target_property(_hy_core_dir hy_core SOURCE_DIR)
list(TRANSFORM _hy_core_sources PREPEND "${_hy_core_dir}/")
add_library(hy_plugin_core STATIC ${_hy_core_sources})
target_include_directories(hy_plugin_core PUBLIC "${_hy_core_dir}/include")
target_link_libraries(hy_plugin_core PUBLIC third_party::nlohmann_json PRIVATE hy_warnings)
target_compile_definitions(hy_plugin_core PRIVATE HY_CORE_IN_PLUGIN)
target_compile_options(hy_plugin_core PRIVATE -fno-gnu-unique)
set_target_properties(hy_plugin_core PROPERTIES POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
add_library(hy_plugin_sdk INTERFACE)
target_include_directories(hy_plugin_sdk INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(hy_plugin_sdk INTERFACE hy_plugin_core)
add_library(hy::plugin_sdk ALIAS hy_plugin_sdk)

# hy_add_plugin(<target> <sources>...): a plugin library; only hy_plugin_* is exported, the static
# libraries inside stay private to it.
function(hy_add_plugin target)
  add_library(${target} MODULE ${ARGN})
  target_link_libraries(${target} PRIVATE hy::plugin_sdk hy_warnings)
  set_target_properties(${target} PROPERTIES
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins")
  # GNU_UNIQUE symbols make glibc keep a library loaded forever: no unloading, no reload.
  target_compile_options(${target} PRIVATE -fno-gnu-unique)
  target_link_options(${target} PRIVATE -Wl,--exclude-libs,ALL -Wl,-Bsymbolic)
endfunction()

hy_add_plugin(hy_plugin_example example/example.cpp)
hy_add_plugin(hy_plugin_example_v2 example/example.cpp)
target_compile_definitions(hy_plugin_example_v2 PRIVATE HY_EXAMPLE_VARIANT=2)
hy_add_plugin(hy_plugin_abi_v1 example/abi_v1.cpp)

hy_add_test(plugin_api SOURCES tests/smoke_test.cpp LABELS python concurrency)
hy_add_test(plugin_api NAME values SOURCES tests/values_test.cpp LABELS python)
hy_add_test(plugin_api NAME host SOURCES tests/host_test.cpp DEPS hy::nodes_std
            LABELS python concurrency)
if(TARGET hy_plugin_api_host)
  add_dependencies(hy_plugin_api_host hy_plugin_example hy_plugin_example_v2 hy_plugin_abi_v1)
  target_compile_definitions(hy_plugin_api_host PRIVATE
    HY_EXAMPLE_PLUGIN="$<TARGET_FILE:hy_plugin_example>"
    HY_EXAMPLE_PLUGIN_V2="$<TARGET_FILE:hy_plugin_example_v2>"
    HY_ABI_V1_PLUGIN="$<TARGET_FILE:hy_plugin_abi_v1>")
endif()
