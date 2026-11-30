# hy::core: Symbol, Value, Graph, Patch, box text, subpatches.
# An empty target for now (card M0-02): the code comes with the module's own cards.
hy_add_module(core DEPS sys)
hy_add_test(core SOURCES tests/smoke_test.cpp LABELS core)
