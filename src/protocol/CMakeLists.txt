# hy::protocol: message types, postcard codec, Snapshot diff/apply.
# An empty target for now (card M0-02): the code comes with the module's own cards.
hy_add_module(protocol DEPS core)
hy_add_test(protocol SOURCES tests/smoke_test.cpp LABELS core proto)
