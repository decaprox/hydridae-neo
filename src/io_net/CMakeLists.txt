# hy::io_net: `http.request`, `http.server`, `ws.client` on Qt Network (07 §4).
if(NOT HY_ENABLE_NET)
  return()
endif()
hy_add_module(io_net SOURCES body.cpp dns.cpp mdns.cpp nodes.cpp DEPS io_runtime nodes_std QT Core Network WebSockets)
hy_add_test(io_net SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_net NAME dns SOURCES tests/dns_test.cpp LABELS devices)
hy_add_test(io_net NAME mdns SOURCES tests/mdns_test.cpp LABELS devices) # Qt: no TSan labels (STATUS, M0-02)
hy_add_test(io_net NAME http SOURCES tests/net_test.cpp LABELS devices) # Qt: no TSan labels (STATUS, M0-02)

# The acceptance of M9 with the ESP32 firmware's own OSC code (09 §2): built without our warnings,
# the firmware keeps its upstream style (Makefile `firmware-test` checks it as is).
if(TARGET hy_io_osc)
  add_library(hy_esp32_osc OBJECT ${CMAKE_SOURCE_DIR}/firmware/esp32/HydridaeLink/src/OscMessage.cpp)
  target_include_directories(hy_esp32_osc PUBLIC ${CMAKE_SOURCE_DIR}/firmware/esp32/test
                                                ${CMAKE_SOURCE_DIR}/firmware/esp32/HydridaeLink/src)
  hy_add_test(io_net NAME esp32 SOURCES tests/esp32_test.cpp DEPS hy::io_osc hy_esp32_osc
              LABELS devices) # Qt: no TSan labels (STATUS, M0-02)
  target_compile_definitions(hy_io_net_esp32 PRIVATE HY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif()
