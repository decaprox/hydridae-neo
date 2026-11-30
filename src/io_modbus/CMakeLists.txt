# hy::io_modbus: Modbus nodes (libmodbus).
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_MODBUS)
  return()
endif()
hy_add_module(io_modbus)
hy_add_test(io_modbus SOURCES tests/smoke_test.cpp LABELS devices)
