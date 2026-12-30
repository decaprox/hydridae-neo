# hy::core: Symbol, Value, Graph, Patch, box text, subpatches.
# So far (card M1-01...M1-05): Symbol, Value, number formatters, JSON <-> Value, ports, box text,
# Graph, Patch, subpatch functions, Timestamp.
hy_add_module(core
  SOURCES symbol.cpp timestamp.cpp array.cpp number_format.cpp value.cpp json.cpp ports.cpp text.cpp graph.cpp patch.cpp subpatch.cpp
  DEPS sys
  EXTERNAL third_party::nlohmann_json)
hy_add_test(core SOURCES tests/smoke_test.cpp LABELS core)
hy_add_test(core NAME symbol SOURCES tests/symbol_test.cpp LABELS core)
hy_add_test(core NAME value SOURCES tests/value_test.cpp LABELS core)
hy_add_test(core NAME number_format SOURCES tests/number_format_test.cpp LABELS core)
if(BUILD_TESTING)
  target_compile_definitions(hy_core_number_format PRIVATE
    HY_VECTORS_DIR="${CMAKE_SOURCE_DIR}/tests/vectors")
endif()
hy_add_test(core NAME json SOURCES tests/json_test.cpp LABELS core)
hy_add_test(core NAME ports SOURCES tests/ports_test.cpp LABELS core)
hy_add_test(core NAME text SOURCES tests/text_test.cpp LABELS core)
hy_add_test(core NAME graph SOURCES tests/graph_test.cpp LABELS core)
hy_add_test(core NAME patch SOURCES tests/patch_test.cpp LABELS core)
if(BUILD_TESTING)
  target_compile_definitions(hy_core_patch PRIVATE HY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif()
hy_add_test(core NAME subpatch SOURCES tests/subpatch_test.cpp LABELS core)
hy_add_test(core NAME timestamp SOURCES tests/timestamp_test.cpp LABELS core)
