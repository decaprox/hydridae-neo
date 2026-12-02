# hy::io_scpi: `scpi` (TCP on QTcpSocket, USBTMC on a thread) (07 §4).
if(NOT HY_ENABLE_SCPI)
  return()
endif()
hy_add_module(io_scpi SOURCES scpi.cpp DEPS io_runtime nodes_std QT Core Network)
hy_add_test(io_scpi SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_scpi NAME fake SOURCES tests/fake_test.cpp LABELS devices) # Qt: no TSan labels (STATUS, M0-02)
