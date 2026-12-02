# hy::sys: Subprocess, FileWatcher, DynLib, paths, environment.
# Paths and environment (M1-01), DynLib (M8-03); the rest comes with the cards that need it.
hy_add_module(sys SOURCES paths.cpp dynlib.cpp EXTERNAL ${CMAKE_DL_LIBS})
hy_add_test(sys SOURCES tests/smoke_test.cpp LABELS core)
hy_add_test(sys NAME paths SOURCES tests/paths_test.cpp LABELS core)
hy_add_test(sys NAME dynlib SOURCES tests/dynlib_test.cpp LABELS core)
