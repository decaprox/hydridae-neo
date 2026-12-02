# hy::plugin_api: hy_plugin.h (C ABI v2, ADR-0014), HyValue <-> Value, the loader and the C++ SDK.
if(NOT HY_ENABLE_PLUGINS)
  return()
endif()
hy_add_module(plugin_api DEPS engine sys)
hy_add_test(plugin_api SOURCES tests/smoke_test.cpp LABELS python concurrency)
hy_add_test(plugin_api NAME values SOURCES tests/values_test.cpp LABELS python)
