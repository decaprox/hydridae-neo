# hy::engine: Scheduler, Engine, Node, Ctx, Registry, library manager, test Harness.
# So far: Time, Scheduler, run loops, Jitter (M2-01); Node, Ctx, Instance, Registry (M2-02);
# Engine with the cascade (M2-03); inbox, EngineHandle, NodeSender, IoRuntime (M2-04); load and live
# edits (M2-05); subpatches (M2-06); libraries, Harness (M2-07).
hy_add_module(engine
  SOURCES time.cpp metrics.cpp sched.cpp ctx.cpp node.cpp inbox.cpp io.cpp engine.cpp engine_subpatch.cpp library.cpp docs.cpp testing.cpp
  DEPS core sys
  EXTERNAL third_party::tomlplusplus)
hy_add_test(engine SOURCES tests/smoke_test.cpp LABELS core engine concurrency)
hy_add_test(engine NAME time SOURCES tests/time_test.cpp LABELS core engine)
hy_add_test(engine NAME sched SOURCES tests/sched_test.cpp LABELS core engine)
hy_add_test(engine NAME run_realtime SOURCES tests/run_realtime_test.cpp LABELS core engine concurrency)
hy_add_test(engine NAME ctx SOURCES tests/ctx_test.cpp LABELS core engine)
hy_add_test(engine NAME registry SOURCES tests/registry_test.cpp LABELS core engine)
hy_add_test(engine NAME cascade SOURCES tests/cascade_test.cpp LABELS core engine)
hy_add_test(engine NAME metrics SOURCES tests/metrics_test.cpp LABELS core engine)
hy_add_test(engine NAME io SOURCES tests/io_test.cpp LABELS core engine concurrency)
hy_add_test(engine NAME load SOURCES tests/load_test.cpp LABELS core engine)
hy_add_test(engine NAME subpatch SOURCES tests/subpatch_engine_test.cpp LABELS core engine)
hy_add_test(engine NAME library SOURCES tests/library_test.cpp LABELS core engine)
if(BUILD_TESTING)
  target_compile_definitions(hy_engine_library PRIVATE HY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif()
hy_add_test(engine NAME harness SOURCES tests/harness_test.cpp LABELS core engine concurrency)
hy_add_test(engine NAME port SOURCES tests/engine_port_test.cpp LABELS core engine concurrency)
hy_add_test(engine NAME docs SOURCES tests/docs_test.cpp LABELS core engine)
hy_add_test(engine NAME id_map SOURCES tests/id_map_test.cpp LABELS core engine)
hy_add_test(engine NAME state SOURCES tests/state_test.cpp LABELS core engine)
