# hy::hub: Hub: clients, editor lock, undo/redo, scopes, subscriptions (04-protocol-server §4-8).
hy_add_module(hub SOURCES hub.cpp lsp_host.cpp session.cpp DEPS engine protocol
              EXTERNAL third_party::nlohmann_json)
hy_add_test(hub SOURCES tests/smoke_test.cpp LABELS core hub concurrency)
hy_add_test(hub NAME hub SOURCES tests/hub_test.cpp LABELS core hub)
if(BUILD_TESTING)
  target_link_libraries(hy_hub_hub PRIVATE hy::nodes_std)
endif()
