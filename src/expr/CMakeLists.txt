# hy::expr: formula lexer, parser and compiler.
# An empty target for now (card M0-02): the code comes with the module's own cards.
hy_add_module(expr)
hy_add_test(expr SOURCES tests/smoke_test.cpp LABELS core)
