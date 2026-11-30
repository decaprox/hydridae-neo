# hy::io_scpi: scpi nodes (TCP).
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_SCPI)
  return()
endif()
hy_add_module(io_scpi DEPS io_runtime nodes_std QT Core Network)
hy_add_test(io_scpi SOURCES tests/smoke_test.cpp LABELS devices)
