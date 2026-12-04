# Library modules in dependency order (01-architecture §3): a module may depend only on the
# ones before it. A module appears in the build when src/<name>/CMakeLists.txt exists; that file
# calls hy_add_module() and hy_add_test(), and returns early when its feature is off. Executables
# (hyd, hy-editor, hy-plugin-example) join in later cards.
set(HY_MODULES
  sys core expr engine protocol hub client nodes_std esp32
  io_runtime server client_qt
  editor_core editor_widgets
  python plugin_api
  io_serial io_esp32 io_osc io_net io_scpi io_midi io_mqtt io_ble io_modbus io_gpio io_sigrok
  cv)

# The modules that may link Qt (the "Qt" column of the table). All others are Qt-free:
# hy_check_module_rules() fails the configuration if one of them reaches Qt.
set(HY_QT_MODULES
  io_runtime server client_qt
  io_serial io_esp32 io_osc io_net io_scpi io_ble
  editor_widgets)

foreach(m IN LISTS HY_MODULES)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${m}/CMakeLists.txt")
    add_subdirectory(${m})
  endif()
endforeach()

# The `hyd` executable joins the modules (it is not one of them).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/hyd/CMakeLists.txt")
  add_subdirectory(hyd)
endif()

# The `hy-editor` executable needs Qt Widgets.
if(TARGET hy_editor_widgets AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/editor/CMakeLists.txt")
  add_subdirectory(editor)
endif()

hy_check_module_rules(ORDER ${HY_MODULES} QT_MODULES ${HY_QT_MODULES})
