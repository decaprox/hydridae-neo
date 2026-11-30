# hy::io_ble: BLE scan and ow18b nodes.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_BLE)
  return()
endif()
hy_add_module(io_ble DEPS io_runtime QT Core Bluetooth)
hy_add_test(io_ble SOURCES tests/smoke_test.cpp LABELS devices)
