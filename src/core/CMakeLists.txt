# hy::core: Symbol, Value, Graph, Patch, box text, subpatches.
# So far (card M1-01): Symbol, Value, number formatters; the rest comes with M1-02...M1-05.
hy_add_module(core
  SOURCES symbol.cpp timestamp.cpp array.cpp number_format.cpp value.cpp
  DEPS sys)
hy_add_test(core SOURCES tests/smoke_test.cpp LABELS core)
hy_add_test(core NAME symbol SOURCES tests/symbol_test.cpp LABELS core)
hy_add_test(core NAME value SOURCES tests/value_test.cpp LABELS core)
hy_add_test(core NAME number_format SOURCES tests/number_format_test.cpp LABELS core)
target_compile_definitions(hy_core_number_format PRIVATE
  HY_VECTORS_DIR="${CMAKE_SOURCE_DIR}/docs/qt-rewrite/vectors")
