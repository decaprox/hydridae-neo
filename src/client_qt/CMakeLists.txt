# hy::client_qt: QWebSocket transport for the client session (04-protocol-server §9).
if(NOT HY_QT_ACTIVE)
  return()
endif()
hy_add_module(client_qt SOURCES websocket_transport.cpp include/hy/client_qt/websocket_transport.hpp
  DEPS client QT Core WebSockets)
set_target_properties(hy_client_qt PROPERTIES AUTOMOC ON)
# Qt's `emit`/`slots` keywords clash with the engine's.
target_compile_definitions(hy_client_qt PUBLIC QT_NO_KEYWORDS)
hy_add_test(client_qt SOURCES tests/smoke_test.cpp LABELS server)
hy_add_qt_test(client_qt NAME session SOURCES tests/session_net_test.cpp LABELS server)
if(TARGET hy_client_qt_session)
  target_link_libraries(hy_client_qt_session PRIVATE hy::server hy::hub hy::nodes_std)
endif()
hy_add_qt_test(client_qt NAME serve SOURCES tests/serve_test.cpp LABELS server)
if(TARGET hy_client_qt_serve)
  target_compile_definitions(hy_client_qt_serve PRIVATE
    HYD_BIN="$<TARGET_FILE:hyd>" HY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_dependencies(hy_client_qt_serve hyd)
endif()
