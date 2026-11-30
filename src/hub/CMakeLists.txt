# hy::hub: Hub: clients, editor lock, undo/redo, scopes, subscriptions.
# An empty target for now (card M0-02): the code comes with the module's own cards.
hy_add_module(hub DEPS engine protocol)
hy_add_test(hub SOURCES tests/smoke_test.cpp LABELS core hub concurrency)
