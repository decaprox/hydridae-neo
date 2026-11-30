# hy::sys: Subprocess, FileWatcher, DynLib, paths, environment.
# An empty target for now (card M0-02): the code comes with the module's own cards.
hy_add_module(sys)
hy_add_test(sys SOURCES tests/smoke_test.cpp LABELS core)
