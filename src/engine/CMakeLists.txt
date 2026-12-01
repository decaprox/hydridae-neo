# hy::engine: Scheduler, Engine, Node, Ctx, Registry, library manager, test Harness.
# So far (card M2-01): Time, Scheduler (event queue, clock modes), run loops, Jitter metrics.
hy_add_module(engine
  SOURCES time.cpp metrics.cpp sched.cpp
  DEPS core)
hy_add_test(engine SOURCES tests/smoke_test.cpp LABELS core engine concurrency)
hy_add_test(engine NAME time SOURCES tests/time_test.cpp LABELS core engine)
hy_add_test(engine NAME sched SOURCES tests/sched_test.cpp LABELS core engine)
hy_add_test(engine NAME run_realtime SOURCES tests/run_realtime_test.cpp LABELS core engine concurrency)
