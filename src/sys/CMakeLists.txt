# hy::sys: Subprocess, FileWatcher, DynLib, paths, environment, real-time scheduling.
# Paths and environment (M1-01), DynLib (M8-03), real-time scheduling and PI mutexes (X-04, X-47);
# the rest comes with the cards that need it.
find_package(Threads REQUIRED)
hy_add_module(sys SOURCES paths.cpp dynlib.cpp rt.cpp pi_mutex.cpp
              EXTERNAL ${CMAKE_DL_LIBS} Threads::Threads)
hy_add_test(sys SOURCES tests/smoke_test.cpp LABELS core)
hy_add_test(sys NAME paths SOURCES tests/paths_test.cpp LABELS core)
hy_add_test(sys NAME dynlib SOURCES tests/dynlib_test.cpp LABELS core)
hy_add_test(sys NAME rt SOURCES tests/rt_test.cpp LABELS core)
