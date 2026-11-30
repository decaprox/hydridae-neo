# hy::nodes_std: standard nodes: io, time, math, flow, store, array, structure, ui, bus.
# An empty target for now (card M0-02): the code comes with the module's own cards.
hy_add_module(nodes_std DEPS engine expr)
hy_add_test(nodes_std SOURCES tests/smoke_test.cpp LABELS core nodes)
