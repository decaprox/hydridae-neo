# hy::io_osc: OSC codec (Qt-free) and `osc.recv` / `osc.send` (07 §4).
if(NOT HY_ENABLE_OSC)
  return()
endif()
hy_add_module(io_osc SOURCES codec.cpp nodes.cpp DEPS io_runtime nodes_std QT Core Network)
hy_add_test(io_osc SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_osc NAME codec SOURCES tests/codec_test.cpp LABELS devices)
hy_add_test(io_osc NAME udp SOURCES tests/udp_test.cpp LABELS devices) # Qt: no TSan labels (STATUS, M0-02)
