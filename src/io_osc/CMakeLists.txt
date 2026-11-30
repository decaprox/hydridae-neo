# hy::io_osc: OSC nodes.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_OSC)
  return()
endif()
hy_add_module(io_osc DEPS io_runtime nodes_std QT Core Network)
hy_add_test(io_osc SOURCES tests/smoke_test.cpp LABELS devices)
