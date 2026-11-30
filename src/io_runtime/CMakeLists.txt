# hy::io_runtime: QtIoRuntime and QtTask: the boundary between the engine and Qt.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_QT_ACTIVE)
  return()
endif()
hy_add_module(io_runtime DEPS engine QT Core)
hy_add_test(io_runtime SOURCES tests/smoke_test.cpp LABELS engine)
