# hy::editor_widgets: the Qt Widgets of the editor (06-editor §1.1): the patch canvas view.
if(NOT HY_QT_ACTIVE)
  return()
endif()
hy_add_module(editor_widgets SOURCES patch_view.cpp include/hy/editor_widgets/patch_view.hpp
  DEPS editor_core QT Core Gui Widgets)
set_target_properties(hy_editor_widgets PROPERTIES AUTOMOC ON)
target_compile_definitions(hy_editor_widgets PUBLIC QT_NO_KEYWORDS)
hy_add_test(editor_widgets SOURCES tests/smoke_test.cpp LABELS editor)
hy_add_qt_test(editor_widgets NAME view SOURCES tests/patch_view_test.cpp LABELS editor)
if(TARGET hy_editor_widgets_view)
  target_link_libraries(hy_editor_widgets_view PRIVATE hy::hub hy::nodes_std Qt6::Widgets)
  target_include_directories(hy_editor_widgets_view PRIVATE ${CMAKE_SOURCE_DIR}/src/client/tests)
endif()
