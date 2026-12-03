# hy::io_sigrok: `sigrok.capture` / `sigrok.scan` through sigrok-cli (07 §5).
if(NOT HY_ENABLE_SIGROK)
  return()
endif()
hy_add_module(io_sigrok SOURCES sigrok.cpp DEPS engine)
hy_add_test(io_sigrok SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_sigrok NAME demo SOURCES tests/demo_test.cpp DEPS hy::nodes_std LABELS devices)
