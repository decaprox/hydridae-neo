# The `hyd` executable (03-engine §13). Not a module of the table in 01 §3: it is the program
# that joins them. `hyd_lib` holds everything but main() so that the tests can link it.
add_library(hyd_lib STATIC trace.cpp libs.cpp commands.cpp devices.cpp engine_settings.cpp
            realtime.cpp)
target_include_directories(hyd_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(hyd_lib PUBLIC hy::nodes_std hy::engine hy::core
                      PRIVATE hy_warnings third_party::nlohmann_json)
# Python (07 §1) and the device modules (07 §3–4): every one that is built (its HY_WITH_* is
# on) registers its nodes.
foreach(m python io_serial io_esp32 io_osc io_midi io_mqtt io_net io_scpi io_modbus io_gpio io_ble io_sigrok cv)
  if(TARGET hy_${m})
    target_link_libraries(hyd_lib PUBLIC hy::${m})
  endif()
endforeach()
# Plugins (07 §2): only when the loader is built (HY_WITH_PLUGINS).
if(TARGET hy_plugin_api)
  target_link_libraries(hyd_lib PUBLIC hy::plugin_api)
  target_compile_definitions(hyd_lib PUBLIC HYD_WITH_PLUGINS)
endif()

add_executable(hyd main.cpp)
target_link_libraries(hyd PRIVATE hyd_lib hy_warnings)
# The Qt IO thread for device nodes (01 §2.1), in `run` too.
if(TARGET hy_io_runtime)
  target_link_libraries(hyd PRIVATE hy::io_runtime)
  target_compile_definitions(hyd PRIVATE HYD_WITH_IO_RUNTIME)
endif()
# `hyd serve` needs the Qt server; without Qt (HY_QT=OFF) the command is not there.
if(TARGET hy_server)
  target_link_libraries(hyd PRIVATE hy::server)
  target_compile_definitions(hyd PRIVATE HYD_WITH_SERVER)
endif()

# Benchmarks of 08 §7 (run by hand on the `release` preset; baseline: tests/perf/baseline.json).
add_executable(hy-bench bench.cpp)
target_link_libraries(hy-bench PRIVATE hyd_lib hy::hub hy::protocol hy_warnings)

if(BUILD_TESTING)
  add_executable(hyd_tests tests/trace_test.cpp tests/commands_test.cpp
                 tests/engine_settings_test.cpp tests/realtime_test.cpp)
  target_link_libraries(hyd_tests PRIVATE hyd_lib third_party::catch2 hy_warnings)
  set_target_properties(hyd_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
  add_test(NAME hyd.trace COMMAND hyd_tests)
  set_tests_properties(hyd.trace PROPERTIES LABELS "core;conformance")

  # The binary on the examples: exit codes and texts of check, fmt, libs and list-nodes.
  find_program(HY_BASH bash)
  if(HY_BASH)
    set(_hyd_cli_plugin "")
    if(TARGET hy_plugin_example)
      set(_hyd_cli_plugin $<TARGET_FILE:hy_plugin_example>)
    endif()
    add_test(NAME hyd.cli COMMAND ${HY_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.sh
             $<TARGET_FILE:hyd> ${CMAKE_SOURCE_DIR} ${_hyd_cli_plugin})
    set_tests_properties(hyd.cli PROPERTIES LABELS "core;conformance")
  endif()

  # The generated reference against the committed one (every ported node, byte for byte).
  find_program(HY_PYTHON3 python3)
  if(HY_PYTHON3)
    add_test(NAME hyd.docs
      COMMAND ${HY_PYTHON3} -I ${CMAKE_SOURCE_DIR}/scripts/ci/docs_subset.py $<TARGET_FILE:hyd>
              ${CMAKE_SOURCE_DIR})
    set_tests_properties(hyd.docs PROPERTIES LABELS "core;conformance")
  endif()

  # The user guide against the program: links, logs, boxes, the patches of examples/guide and nodes.
  if(HY_PYTHON3)
    add_test(NAME hyd.guide
      COMMAND ${HY_PYTHON3} -I ${CMAKE_SOURCE_DIR}/docs/tools/check_guide.py $<TARGET_FILE:hyd>
              ${CMAKE_SOURCE_DIR})
    set_tests_properties(hyd.guide PROPERTIES LABELS "core;conformance" PROCESSORS 6)
  endif()

  # Entries that need Python run when hy::python is built (M7).
  set(_hyd_golden_skip "needs-python")
  if(TARGET hy_python)
    set(_hyd_golden_skip "")
  endif()
  set(_hyd_golden_skip_ids "")
  if(NOT TARGET hy_cv)
    set(_hyd_golden_skip_ids "help/video") # the `video` node is in hy::cv
  endif()
  # The Rust oracle's golden traces against this build (08 §3): only the entries listed in
  # golden/passing-cpp.txt (the list grows with the stages; the full corpus is the M3+ goal).
  find_program(HY_BASH bash)
  if(HY_BASH)
    add_test(NAME hyd.golden
      COMMAND ${CMAKE_COMMAND} -E env "HYD=$<TARGET_FILE:hyd>" "SKIP=${_hyd_golden_skip}"
              "SKIP_IDS=${_hyd_golden_skip_ids}"
              "LIST=${CMAKE_SOURCE_DIR}/tests/golden/passing-cpp.txt"
              ${HY_BASH} ${CMAKE_SOURCE_DIR}/tests/golden/check.sh
      WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(hyd.golden PROPERTIES LABELS "core;conformance")
  endif()
endif()
