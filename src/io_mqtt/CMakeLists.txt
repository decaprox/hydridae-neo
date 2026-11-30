# hy::io_mqtt: MQTT nodes (libmosquitto).
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_MQTT)
  return()
endif()
hy_add_module(io_mqtt)
hy_add_test(io_mqtt SOURCES tests/smoke_test.cpp LABELS devices)
