# hy::io_gpio: `gpio.in`, `gpio.out`, `gpio.lines` on libgpiod >= 2 (07 §4).
if(NOT HY_ENABLE_GPIO)
  return()
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(HY_LIBGPIOD REQUIRED IMPORTED_TARGET libgpiod>=2.0)
hy_add_module(io_gpio SOURCES gpio.cpp DEPS engine EXTERNAL PkgConfig::HY_LIBGPIOD)
hy_add_test(io_gpio SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_gpio NAME lines SOURCES tests/lines_test.cpp DEPS hy::nodes_std LABELS devices)
