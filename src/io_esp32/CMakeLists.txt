# hy::io_esp32: the `esp32` node (an ESP32 on a serial port with a firmware made in the patch):
# QSerialPort and the PlatformIO process on the IO thread. The model is hy::esp32 (Qt-free).
if(NOT HY_ENABLE_SERIAL)
  return()
endif()
hy_add_module(io_esp32 SOURCES nodes.cpp DEPS esp32 io_runtime nodes_std QT Core SerialPort)
hy_add_test(io_esp32 SOURCES tests/pty_test.cpp LABELS devices) # Qt: no TSan labels (STATUS, M0-02)
