# A miniature module tree for tests/tools/test_module_rules.py: the dependency rules of
# 01-architecture §3 (cmake/HyRules.cmake) run against it, one scenario per -DCASE=<name>.
# Needs no compiler and no Qt: Qt6::Core below is a stand-in target.
cmake_minimum_required(VERSION 3.25)
project(hy_module_rules_fixture LANGUAGES NONE)

list(APPEND CMAKE_MODULE_PATH "${HY_CMAKE_DIR}")
include(HyModule)
include(HyRules)

add_library(Qt6::Core INTERFACE IMPORTED)

# Table order, lowest first. `qtmod` is the only module that may link Qt.
set(order low mid qtmod high)
set(qt_modules qtmod)

hy_add_module(low)
hy_add_module(mid DEPS low)
hy_add_module(qtmod DEPS mid QT Core)
hy_add_module(high DEPS mid)
set(tested low mid qtmod high)

if(CASE STREQUAL "ok")
  # nothing: the tree above is what the rules allow

elseif(CASE STREQUAL "qt_directly")
  target_link_libraries(hy_mid INTERFACE Qt6::Core)

elseif(CASE STREQUAL "qt_through_a_module")
  # `high` is not a Qt module and now reaches Qt through one that is.
  target_link_libraries(hy_high INTERFACE hy::qtmod)

elseif(CASE STREQUAL "qt_by_flag")
  target_link_libraries(hy_low INTERFACE -lQt6Core)

elseif(CASE STREQUAL "upward")
  target_link_libraries(hy_low INTERFACE hy::high)

elseif(CASE STREQUAL "not_in_the_table")
  hy_add_module(stray DEPS low)
  list(APPEND tested stray)

elseif(CASE STREQUAL "no_test")
  list(REMOVE_ITEM tested mid)

else()
  message(FATAL_ERROR "unknown CASE '${CASE}'")
endif()

set_property(GLOBAL PROPERTY HY_MODULES_TESTED ${tested})
hy_check_module_rules(ORDER ${order} QT_MODULES ${qt_modules})
