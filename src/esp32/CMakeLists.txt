# hy::esp32: the firmware of an `esp32` node (Qt-free): the board's pins, the config, the binary
# link to the board, the generated PlatformIO project. The node itself is in io_esp32; the editor's
# firmware designer uses this module too.
set(_hy_hylink "${CMAKE_SOURCE_DIR}/firmware/esp32/hyserial/hylink.h")
set(_hy_hylink_cpp "${CMAKE_CURRENT_BINARY_DIR}/hylink_source.cpp")
add_custom_command(
  OUTPUT "${_hy_hylink_cpp}"
  COMMAND ${CMAKE_COMMAND} -DSRC=${_hy_hylink} -DOUT=${_hy_hylink_cpp}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake
  DEPENDS "${_hy_hylink}" "${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake"
  COMMENT "Embedding hylink.h")
hy_add_module(esp32 SOURCES board.cpp config.cpp wire.cpp firmware.cpp "${_hy_hylink_cpp}"
              DEPS core EXTERNAL third_party::nlohmann_json)
hy_add_test(esp32 SOURCES tests/esp32_test.cpp LABELS core devices)
if(BUILD_TESTING)
  target_include_directories(hy_esp32_tests PRIVATE "${CMAKE_SOURCE_DIR}/firmware/esp32/hyserial")
  target_compile_definitions(hy_esp32_tests PRIVATE HY_HYLINK_PATH="${_hy_hylink}")
endif()
