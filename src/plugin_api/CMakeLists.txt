# hy::plugin_api: hy_plugin.h, plugin loader, C++ SDK.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_PLUGINS)
  return()
endif()
hy_add_module(plugin_api DEPS engine sys)
hy_add_test(plugin_api SOURCES tests/smoke_test.cpp LABELS python concurrency)
