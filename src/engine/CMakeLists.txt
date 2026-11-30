# hy::engine: Scheduler, Engine, Node, Ctx, Registry, library manager, test Harness.
# An empty target for now (card M0-02): the code comes with the module's own cards.
hy_add_module(engine DEPS core)
hy_add_test(engine SOURCES tests/smoke_test.cpp LABELS core engine concurrency)
