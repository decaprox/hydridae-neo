# hy::client_qt: QWebSocket transport for the client session.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_QT_ACTIVE)
  return()
endif()
hy_add_module(client_qt DEPS client QT Core WebSockets)
hy_add_test(client_qt SOURCES tests/smoke_test.cpp LABELS server)
