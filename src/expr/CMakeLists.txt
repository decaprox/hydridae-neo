# hy::expr: formula lexer, parser and compiler (05-nodes §6). No dependencies.
hy_add_module(expr SOURCES expr.cpp)
hy_add_test(expr SOURCES tests/smoke_test.cpp LABELS core)
hy_add_test(expr NAME expr SOURCES tests/expr_test.cpp LABELS core)
