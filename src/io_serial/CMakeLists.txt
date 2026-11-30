# hy::io_serial: serial nodes.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_SERIAL)
  return()
endif()
hy_add_module(io_serial DEPS io_runtime nodes_std QT Core SerialPort)
hy_add_test(io_serial SOURCES tests/smoke_test.cpp LABELS devices)
