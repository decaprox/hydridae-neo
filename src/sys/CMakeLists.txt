# hy::sys: Subprocess, FileWatcher, DynLib, paths, environment.
# For now only paths and environment (card M1-01); the rest comes with the cards that need it.
hy_add_module(sys SOURCES paths.cpp)
hy_add_test(sys SOURCES tests/smoke_test.cpp LABELS core)
hy_add_test(sys NAME paths SOURCES tests/paths_test.cpp LABELS core)
