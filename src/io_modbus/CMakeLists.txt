# hy::io_modbus: `modbus` on libmodbus, on a thread of the node (07 §4).
if(NOT HY_ENABLE_MODBUS)
  return()
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(HY_LIBMODBUS REQUIRED IMPORTED_TARGET libmodbus)
hy_add_module(io_modbus SOURCES modbus.cpp DEPS engine EXTERNAL PkgConfig::HY_LIBMODBUS)
hy_add_test(io_modbus SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_modbus NAME fake SOURCES tests/fake_test.cpp DEPS hy::nodes_std
            LABELS devices concurrency)
