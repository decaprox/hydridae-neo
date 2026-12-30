# hy::nodes_std: standard nodes: io, time, math, flow, store, array, structure, ui, bus.
# So far (card M2-08): the minimal set of M2 - print, bang, loadbang, metro, delay, counter, the
# binary operators, trigger, select, send/receive/value, inlet/outlet/p/clone, float/int. The
# rest comes with M3.
hy_add_module(nodes_std
  SOURCES io.cpp time.cpp store.cpp math.cpp expr.cpp flow.cpp control.cpp bus.cpp structure.cpp signal.cpp dsp.cpp array.cpp gen.cpp lists.cpp dicts.cpp csv.cpp bin.cpp ui.cpp nodes_std.cpp
  DEPS engine expr
  EXTERNAL third_party::pocketfft)
hy_add_test(nodes_std SOURCES tests/smoke_test.cpp LABELS core nodes)
hy_add_test(nodes_std NAME nodes SOURCES tests/nodes_test.cpp LABELS core nodes)
hy_add_test(nodes_std NAME language SOURCES tests/language_test.cpp LABELS core nodes)
hy_add_test(nodes_std NAME dsp SOURCES tests/dsp_test.cpp LABELS core nodes)
if(BUILD_TESTING)
  target_include_directories(hy_nodes_std_dsp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()
hy_add_test(nodes_std NAME array SOURCES tests/array_test.cpp LABELS core nodes)
if(BUILD_TESTING)
  target_include_directories(hy_nodes_std_array PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()
hy_add_test(nodes_std NAME expr SOURCES tests/expr_test.cpp LABELS core nodes)
if(BUILD_TESTING)
  target_include_directories(hy_nodes_std_expr PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()
hy_add_test(nodes_std NAME ui SOURCES tests/ui_test.cpp LABELS core nodes)
hy_add_test(nodes_std NAME gen SOURCES tests/gen_test.cpp LABELS core nodes)
hy_add_test(nodes_std NAME dicts SOURCES tests/dicts_test.cpp LABELS core nodes)
