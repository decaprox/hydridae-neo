# hy::io_net: `http.request`, `http.server`, `ws.client` on Qt Network (07 §4).
if(NOT HY_ENABLE_NET)
  return()
endif()
hy_add_module(io_net SOURCES body.cpp dns.cpp mdns.cpp nodes.cpp DEPS io_runtime nodes_std QT Core Network WebSockets)
hy_add_test(io_net SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_net NAME dns SOURCES tests/dns_test.cpp LABELS devices)
hy_add_test(io_net NAME mdns SOURCES tests/mdns_test.cpp LABELS devices concurrency)
hy_add_test(io_net NAME http SOURCES tests/net_test.cpp LABELS devices concurrency)
