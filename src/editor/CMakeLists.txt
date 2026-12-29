# The `hy-editor` executable (06-editor §2). Not a module: it is the program that joins them.
add_executable(hy-editor main.cpp screenshot.cpp)
target_link_libraries(hy-editor PRIVATE hy::editor_widgets hy_warnings)
