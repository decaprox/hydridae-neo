# hy::server: QWebSocketServer and the prioritised send queue (04-protocol-server §1, §4, §8).
if(NOT HY_QT_ACTIVE)
  return()
endif()
hy_add_module(server SOURCES send_queue.cpp server.cpp include/hy/server/server.hpp DEPS hub io_runtime QT Core Network WebSockets)
set_target_properties(hy_server PROPERTIES AUTOMOC ON)
# Qt's `emit`/`slots` keywords clash with the engine's (`Ctx::emit`).
target_compile_definitions(hy_server PUBLIC QT_NO_KEYWORDS)
hy_add_test(server SOURCES tests/smoke_test.cpp LABELS server concurrency)
hy_add_test(server NAME queue SOURCES tests/send_queue_test.cpp LABELS server)
# No `concurrency` label on the QtTest targets: the system Qt Test library is not built with TSan,
# and its "QtTest Watchdog" thread makes every QtTest executable report a race under the `tsan`
# preset.
hy_add_qt_test(server NAME qttest SOURCES tests/qttest_smoke.cpp LABELS server)
hy_add_qt_test(server NAME net SOURCES tests/server_net_test.cpp LABELS server)
if(TARGET hy_server_net)
  target_link_libraries(hy_server_net PRIVATE hy::nodes_std)
endif()
