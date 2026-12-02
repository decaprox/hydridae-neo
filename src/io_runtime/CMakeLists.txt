# hy::io_runtime: QtIoRuntime and QtTask: the boundary between the engine and Qt (01 §2.1).
if(NOT HY_QT_ACTIVE)
  return()
endif()
hy_add_module(io_runtime SOURCES qt_io_runtime.cpp DEPS engine QT Core)
# Node code says ctx.emit(): Qt must not define `emit`, `slots`, `signals` (01 §8).
target_compile_definitions(hy_io_runtime PUBLIC QT_NO_KEYWORDS)
hy_add_test(io_runtime SOURCES tests/smoke_test.cpp LABELS engine)
hy_add_test(io_runtime NAME qt SOURCES tests/qt_io_runtime_test.cpp LABELS engine) # Qt: no TSan (STATUS, M0-02)
