# hy::server: QWebSocketServer and the prioritised send queue.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_QT_ACTIVE)
  return()
endif()
hy_add_module(server DEPS hub io_runtime QT Core Network WebSockets)
hy_add_test(server SOURCES tests/smoke_test.cpp LABELS server concurrency)
# No `concurrency` label here: the system Qt Test library is not built with TSan, and its
# "QtTest Watchdog" thread makes every QtTest executable report a race under the `tsan` preset.
hy_add_qt_test(server NAME qttest SOURCES tests/qttest_smoke.cpp LABELS server)
