# Dependency rules of 01-architecture §3, checked while CMake configures.
#
# hy_check_module_rules(ORDER <module>... QT_MODULES <module>...)
#   ORDER        every module in table order: a module may depend only on modules before it.
#   QT_MODULES   the modules that may link Qt; every other module must not, neither directly
#                nor through anything it links ("не линкуются с Qt").
# Violations are reported all at once (SEND_ERROR), so the build never gets as far as a link
# line that is already wrong. Also checks, when BUILD_TESTING is on, that every module has a
# test (hy_add_test in HyTest.cmake).
#
# Call it once, after the last hy_add_module().
include_guard(GLOBAL)

# Names that mean "Qt": imported targets (Qt6::Core, Qt::Core), bare library names (Qt6Core)
# and linker flags (-lQt6Core).
set(_HY_QT_NAME_REGEX "^(-l)?(Qt[0-9]*::|Qt[0-9][A-Z])")

# _hy_resolve_alias(<id> <out>)
function(_hy_resolve_alias id out)
  if(TARGET "${id}")
    get_target_property(aliased "${id}" ALIASED_TARGET)
    if(aliased)
      set(id "${aliased}")
    endif()
  endif()
  set(${out} "${id}" PARENT_SCOPE)
endfunction()

# _hy_qt_link_chain(<target> <out>)
# Walks everything <target> links (directly or transitively, PRIVATE ones included, since a
# static library hands them to its consumers) and sets <out> to the first path that reaches Qt,
# e.g. "hy_high -> hy_qtmod -> Qt6::Core"; empty when there is none.
function(_hy_qt_link_chain target out)
  set(${out} "" PARENT_SCOPE)
  set(queue "${target}")
  set(seen "")
  string(MAKE_C_IDENTIFIER "${target}" key)
  set(parent_${key} "")

  # Not `while(queue)`: if() reads a value ending in "-NOTFOUND", or just "OFF", as false.
  while(TRUE)
    list(LENGTH queue queue_length)
    if(queue_length EQUAL 0)
      break()
    endif()
    list(POP_FRONT queue cur)
    if(cur IN_LIST seen)
      continue()
    endif()
    list(APPEND seen "${cur}")

    if(cur MATCHES "${_HY_QT_NAME_REGEX}")
      set(chain "${cur}")
      set(node "${cur}")
      while(TRUE)
        string(MAKE_C_IDENTIFIER "${node}" node_key)
        if(parent_${node_key} STREQUAL "")
          break()
        endif()
        set(node "${parent_${node_key}}")
        list(PREPEND chain "${node}")
      endwhile()
      list(JOIN chain " -> " text)
      set(${out} "${text}" PARENT_SCOPE)
      return()
    endif()

    if(NOT TARGET "${cur}")
      continue()
    endif()
    set(libs "")
    foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
      get_target_property(value "${cur}" ${property})
      if(value)  # an unset property reads as "value-NOTFOUND", which is false
        list(APPEND libs "${value}")
      endif()
    endforeach()
    foreach(entry IN LISTS libs)
      # An entry may be a generator expression such as $<LINK_ONLY:hy::sys>: pick the names out.
      string(REGEX MATCHALL "[A-Za-z0-9_.+-]+(::[A-Za-z0-9_.+-]+)*" ids "${entry}")
      foreach(id IN LISTS ids)
        _hy_resolve_alias("${id}" id)
        string(MAKE_C_IDENTIFIER "${id}" id_key)
        if(NOT DEFINED parent_${id_key})
          set(parent_${id_key} "${cur}")
          list(APPEND queue "${id}")
        endif()
      endforeach()
    endforeach()
  endwhile()
endfunction()

function(hy_check_module_rules)
  cmake_parse_arguments(PARSE_ARGV 0 R "" "" "ORDER;QT_MODULES")

  get_property(defined GLOBAL PROPERTY HY_MODULES_DEFINED)
  get_property(tested GLOBAL PROPERTY HY_MODULES_TESTED)

  foreach(q IN LISTS R_QT_MODULES)
    if(NOT q IN_LIST R_ORDER)
      message(SEND_ERROR "hy_check_module_rules: QT_MODULES names '${q}', which is not in ORDER.")
    endif()
  endforeach()

  foreach(m IN LISTS defined)
    list(FIND R_ORDER "${m}" index)
    if(index EQUAL -1)
      message(SEND_ERROR "Module '${m}' is not in the module list (src/CMakeLists.txt, HY_MODULES): "
                         "add it in table order (01-architecture §3).")
      continue()
    endif()

    # 1. Dependencies go down the table: only modules listed earlier. This also rules out cycles.
    get_target_property(links hy_${m} INTERFACE_LINK_LIBRARIES)
    foreach(entry IN LISTS links)
      if(entry MATCHES "^hy::(.+)$")
        set(dep "${CMAKE_MATCH_1}")
        list(FIND R_ORDER "${dep}" dep_index)
        if(dep_index EQUAL -1 OR NOT dep_index LESS index)
          message(SEND_ERROR "Module '${m}' depends on '${dep}', which is not above it in the "
                             "module table (01-architecture §3: dependencies go down, no cycles).")
        endif()
      endif()
    endforeach()

    # 2. Only the modules marked as Qt ones may link Qt.
    if(NOT m IN_LIST R_QT_MODULES)
      _hy_qt_link_chain(hy_${m} chain)
      if(NOT chain STREQUAL "")
        message(SEND_ERROR "Module '${m}' must not link Qt (01-architecture §3), but it does: "
                           "${chain}")
      endif()
    endif()

    # 3. Every module has a test.
    if(BUILD_TESTING AND NOT m IN_LIST tested)
      message(SEND_ERROR "Module '${m}' has no test: add tests/*.cpp and hy_add_test(${m} ...) "
                         "(card M0-02: every module has a target, a test and a CTest label).")
    endif()
  endforeach()
endfunction()
