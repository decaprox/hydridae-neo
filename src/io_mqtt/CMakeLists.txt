# hy::io_mqtt: `mqtt.sub` / `mqtt.pub` on libmosquitto; payload codec (07 §4).
if(NOT HY_ENABLE_MQTT)
  return()
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(HY_MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)
hy_add_module(io_mqtt SOURCES payload.cpp nodes.cpp DEPS engine EXTERNAL PkgConfig::HY_MOSQUITTO)
hy_add_test(io_mqtt SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_mqtt NAME payload SOURCES tests/payload_test.cpp LABELS devices)
hy_add_test(io_mqtt NAME broker SOURCES tests/broker_test.cpp tests/mini_broker.cpp
            DEPS hy::nodes_std LABELS devices concurrency)
