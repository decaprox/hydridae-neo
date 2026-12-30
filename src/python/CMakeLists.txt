# hy::python: embedded CPython 3.14 + pybind11 (07 §1): the SDK, the `py` node, `.py` libraries,
# value converters.
if(NOT HY_ENABLE_PYTHON)
  return()
endif()
set(PYBIND11_FINDPYTHON ON) # FindPython, not the deprecated FindPythonLibs (CMP0148)
find_package(pybind11 3.0 CONFIG REQUIRED)

set(_hy_sdk "${CMAKE_SOURCE_DIR}/python/hydridae/__init__.py")
set(_hy_sdk_cpp "${CMAKE_CURRENT_BINARY_DIR}/sdk_source.cpp")
add_custom_command(
  OUTPUT "${_hy_sdk_cpp}"
  COMMAND ${CMAKE_COMMAND} -DSDK=${_hy_sdk} -DOUT=${_hy_sdk_cpp}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/embed_sdk.cmake
  DEPENDS "${_hy_sdk}" ${CMAKE_CURRENT_SOURCE_DIR}/embed_sdk.cmake
  COMMENT "Embedding the hydridae SDK")

hy_add_module(python SOURCES runtime.cpp conv.cpp node.cpp watchdog.cpp libs.cpp "${_hy_sdk_cpp}" DEPS engine EXTERNAL pybind11::embed)
hy_add_test(python SOURCES tests/smoke_test.cpp LABELS python concurrency)
hy_add_test(python NAME runtime SOURCES tests/runtime_test.cpp LABELS python)
hy_add_test(python NAME node SOURCES tests/node_test.cpp DEPS hy::nodes_std LABELS python)
hy_add_test(python NAME watchdog SOURCES tests/watchdog_test.cpp DEPS hy::nodes_std LABELS python concurrency)
hy_add_test(python NAME stop SOURCES tests/stop_test.cpp DEPS hy::nodes_std LABELS python concurrency)
hy_add_test(python NAME libs SOURCES tests/libs_test.cpp DEPS hy::nodes_std LABELS python)
hy_add_test(python NAME venv SOURCES tests/venv_test.cpp LABELS python)
if(BUILD_TESTING)
  target_compile_definitions(hy_python_libs PRIVATE HY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif()
