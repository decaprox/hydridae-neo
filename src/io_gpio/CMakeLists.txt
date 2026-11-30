# hy::io_gpio: GPIO nodes (libgpiod >= 2).
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_GPIO)
  return()
endif()
hy_add_module(io_gpio)
hy_add_test(io_gpio SOURCES tests/smoke_test.cpp LABELS devices)
