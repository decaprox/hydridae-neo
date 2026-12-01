# hy::client: Session (state mirror) and the abstract Transport (04-protocol-server §9).
hy_add_module(client SOURCES session.cpp DEPS protocol)
hy_add_test(client SOURCES tests/smoke_test.cpp LABELS core hub)
hy_add_test(client NAME session SOURCES tests/session_test.cpp LABELS core hub)
target_link_libraries(hy_client_session PRIVATE hy::hub hy::nodes_std)
target_include_directories(hy_client_session PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
