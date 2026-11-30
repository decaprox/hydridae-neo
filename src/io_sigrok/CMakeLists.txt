# hy::io_sigrok: sigrok-cli subprocess nodes.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_SIGROK)
  return()
endif()
hy_add_module(io_sigrok DEPS sys)
hy_add_test(io_sigrok SOURCES tests/smoke_test.cpp LABELS devices)
