# hy_add_module(<name>
#     [SOURCES <file>...]        # relative to the calling directory; none = header-only/empty
#     [DEPS <module>...]         # other hy modules by short name -> hy::<module>
#     [EXTERNAL <target>...]     # any other target (third-party, system libraries)
#     [QT <component>...])       # Qt6 components, linked as Qt6::<component>
#
# Layout (01-architecture §3): src/<name>/include/hy/<name>/*.hpp, src/<name>/*.cpp.
# Creates target hy_<name> with the alias hy::<name>. Our own sources get hy_warnings; a module
# without sources becomes an INTERFACE target, so a green build on empty modules is possible.
# Every module is recorded in the global property HY_MODULES_DEFINED: hy_check_module_rules()
# (HyRules.cmake) checks the dependency rules of 01 §3 against it.
include_guard(GLOBAL)

function(hy_add_module name)
  cmake_parse_arguments(PARSE_ARGV 1 M "" "" "SOURCES;DEPS;EXTERNAL;QT")

  set(target "hy_${name}")
  set(include_dir "${CMAKE_CURRENT_SOURCE_DIR}/include")

  set(deps "")
  foreach(d IN LISTS M_DEPS)
    list(APPEND deps "hy::${d}")
  endforeach()
  foreach(c IN LISTS M_QT)
    if(NOT TARGET Qt6::${c})
      hy_require_qt(${c})
    endif()
    list(APPEND deps "Qt6::${c}")
  endforeach()
  list(APPEND deps ${M_EXTERNAL})

  if(M_SOURCES)
    add_library(${target} STATIC ${M_SOURCES})
    target_include_directories(${target} PUBLIC "${include_dir}")
    target_link_libraries(${target} PUBLIC ${deps} PRIVATE hy_warnings)
  else()
    add_library(${target} INTERFACE)
    target_include_directories(${target} INTERFACE "${include_dir}")
    target_link_libraries(${target} INTERFACE ${deps})
  endif()
  add_library(hy::${name} ALIAS ${target})
  set_property(GLOBAL APPEND PROPERTY HY_MODULES_DEFINED "${name}")
endfunction()
