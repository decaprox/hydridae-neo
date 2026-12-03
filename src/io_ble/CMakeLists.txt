# hy::io_ble: the OWON decoder and `ow18b` / `ble.scan` on Qt Bluetooth (07 §4.1).
if(NOT HY_ENABLE_BLE)
  return()
endif()
hy_add_module(io_ble SOURCES owon.cpp nodes.cpp DEPS io_runtime QT Core Bluetooth)
hy_add_test(io_ble SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_ble NAME owon SOURCES tests/owon_test.cpp DEPS hy::nodes_std LABELS devices)
