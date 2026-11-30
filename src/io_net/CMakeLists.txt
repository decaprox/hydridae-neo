# hy::io_net: http.* and ws.client nodes.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_NET)
  return()
endif()
hy_add_module(io_net DEPS io_runtime nodes_std QT Core Network WebSockets)
hy_add_test(io_net SOURCES tests/smoke_test.cpp LABELS devices)
