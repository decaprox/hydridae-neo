# hy::editor_widgets: the Qt Widgets of the editor (06-editor §1.1): the patch canvas view, the
# main window with its docks and menus.
if(NOT HY_QT_ACTIVE)
  return()
endif()
# the SDK text for the language server of the code fields (the engine embeds the same file)
set(_hy_ed_sdk "${CMAKE_SOURCE_DIR}/python/hydridae/__init__.py")
set(_hy_ed_sdk_cpp "${CMAKE_CURRENT_BINARY_DIR}/sdk_source.cpp")
add_custom_command(
  OUTPUT "${_hy_ed_sdk_cpp}"
  COMMAND ${CMAKE_COMMAND} -DSDK=${_hy_ed_sdk} -DOUT=${_hy_ed_sdk_cpp} -DNS=hy::editor_widgets
          -DHEADER=hy/editor_widgets/python_lsp.hpp
          -P ${CMAKE_SOURCE_DIR}/src/python/embed_sdk.cmake
  DEPENDS "${_hy_ed_sdk}" ${CMAKE_SOURCE_DIR}/src/python/embed_sdk.cmake
  VERBATIM)
hy_add_module(editor_widgets
  SOURCES patch_view.cpp python_lsp.cpp code_completer.cpp code_overlay.cpp patch_preview.cpp "${_hy_ed_sdk_cpp}" main_window.cpp inspector_view.cpp dialogs.cpp python_highlighter.cpp widgets_draw.cpp panel_window.cpp icons.cpp palette_view.cpp style.cpp note_editor.cpp shell.cpp floating_window.cpp widgets_list.cpp note_bar.cpp align_bar.cpp layout_aids.cpp drawing.cpp plot_view.cpp dialogs.cpp firmware_designer.cpp presets_popup.cpp file_tools.cpp command_line.cpp reference_window.cpp node_help.cpp
          include/hy/editor_widgets/patch_view.hpp include/hy/editor_widgets/main_window.hpp
          include/hy/editor_widgets/inspector_view.hpp
          include/hy/editor_widgets/dialogs.hpp
          include/hy/editor_widgets/python_highlighter.hpp
          include/hy/editor_widgets/widgets_draw.hpp
          include/hy/editor_widgets/panel_window.hpp
          include/hy/editor_widgets/icons.hpp include/hy/editor_widgets/style.hpp include/hy/editor_widgets/note_editor.hpp include/hy/editor_widgets/palette_view.hpp include/hy/editor_widgets/shell.hpp include/hy/editor_widgets/floating_window.hpp include/hy/editor_widgets/widgets_list.hpp include/hy/editor_widgets/note_bar.hpp include/hy/editor_widgets/align_bar.hpp include/hy/editor_widgets/layout_aids.hpp include/hy/editor_widgets/drawing.hpp include/hy/editor_widgets/typed_field.hpp include/hy/editor_widgets/choice_menu.hpp include/hy/editor_widgets/python_lsp.hpp include/hy/editor_widgets/code_completer.hpp include/hy/editor_widgets/code_overlay.hpp include/hy/editor_widgets/patch_preview.hpp include/hy/editor_widgets/firmware_designer.hpp include/hy/editor_widgets/presets_popup.hpp include/hy/editor_widgets/file_tools.hpp include/hy/editor_widgets/command_line.hpp include/hy/editor_widgets/reference_window.hpp include/hy/editor_widgets/node_help.hpp
          include/hy/editor_widgets/dialogs.hpp
  DEPS editor_core client_qt esp32 QT Core Gui Widgets)
set_target_properties(hy_editor_widgets PROPERTIES AUTOMOC ON)
# the example patches behind F1 (node_help.cpp)
file(GLOB _hy_ed_examples CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/examples/nodes/*.hyp"
     "${CMAKE_SOURCE_DIR}/examples/help/*.hyp")
qt_add_resources(hy_editor_widgets hy_node_examples PREFIX "/hydridae"
                 BASE "${CMAKE_SOURCE_DIR}/examples" FILES ${_hy_ed_examples})
target_compile_definitions(hy_editor_widgets PUBLIC QT_NO_KEYWORDS)
hy_add_test(editor_widgets SOURCES tests/smoke_test.cpp LABELS editor)
hy_add_qt_test(editor_widgets NAME view SOURCES tests/patch_view_test.cpp LABELS editor)
hy_add_qt_test(editor_widgets NAME widgets SOURCES tests/widgets_draw_test.cpp LABELS editor)
hy_add_qt_test(editor_widgets NAME window SOURCES tests/main_window_test.cpp LABELS editor)
hy_add_qt_test(editor_widgets NAME firmware SOURCES tests/firmware_designer_test.cpp LABELS editor)
foreach(t view window widgets firmware app)
  if(TARGET hy_editor_widgets_${t})
    target_link_libraries(hy_editor_widgets_${t} PRIVATE hy::hub hy::nodes_std hy::server Qt6::Widgets)
    target_include_directories(hy_editor_widgets_${t} PRIVATE ${CMAKE_SOURCE_DIR}/src/client/tests)
    target_compile_definitions(hy_editor_widgets_${t} PRIVATE HY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  endif()
endforeach()
# hy-editor against hyd serve, as processes (the binaries are built by their own directories).
hy_add_qt_test(editor_widgets NAME app SOURCES tests/app_test.cpp LABELS editor)
if(TARGET hy_editor_widgets_app)
  target_compile_definitions(hy_editor_widgets_app PRIVATE
    HYD_BIN="$<TARGET_FILE:hyd>" EDITOR_BIN="$<TARGET_FILE:hy-editor>"
    HY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_dependencies(hy_editor_widgets_app hyd hy-editor)
endif()
