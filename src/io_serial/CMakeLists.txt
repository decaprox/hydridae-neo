# hy::io_serial: `serial` and `serial.ports` (07 §4): QSerialPort on the IO thread; framing.
if(NOT HY_ENABLE_SERIAL)
  return()
endif()
hy_add_module(io_serial SOURCES framing.cpp nodes.cpp DEPS io_runtime nodes_std QT Core SerialPort)
hy_add_test(io_serial SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_serial NAME framing SOURCES tests/framing_test.cpp LABELS devices)
hy_add_test(io_serial NAME pty SOURCES tests/pty_test.cpp LABELS devices) # Qt: no TSan labels (STATUS, M0-02)
