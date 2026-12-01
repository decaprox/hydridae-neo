# hy::editor_core: the Qt-free core of the editor: canvas geometry (06-editor §4-5, §7).
hy_add_module(editor_core SOURCES geometry.cpp DEPS client)
hy_add_test(editor_core SOURCES tests/smoke_test.cpp LABELS core editor)
hy_add_test(editor_core NAME geometry SOURCES tests/geometry_test.cpp LABELS core editor)
