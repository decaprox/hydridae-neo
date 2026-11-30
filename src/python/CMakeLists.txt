# hy::python: py node, .py libraries, value converters.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_PYTHON)
  return()
endif()
hy_add_module(python DEPS engine)
hy_add_test(python SOURCES tests/smoke_test.cpp LABELS python concurrency)
