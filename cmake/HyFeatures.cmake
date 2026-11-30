# Qt and optional device features (01-architecture §3).
#
#   HY_QT=ON|OFF            build the Qt modules (editor, server, Qt devices). Qt >= 6.8.
#   HY_WITH_<X>=ON|OFF|AUTO one switch per device/feature; AUTO (default) enables it when its
#                           dependencies are found, with a one-line reason when it does not.
#                           ON with a missing dependency is a configure error.
#
# Results: HY_QT_ACTIVE and HY_ENABLE_<X> (plain TRUE/FALSE variables for the rest of the tree).
include_guard(GLOBAL)

set(HY_QT_MIN_VERSION 6.8)
option(HY_QT "Build the Qt-based modules (editor, server, Qt devices)" ON)

set(HY_QT_ACTIVE OFF)
if(HY_QT)
  find_package(Qt6 ${HY_QT_MIN_VERSION} QUIET COMPONENTS Core)
  if(Qt6_FOUND)
    set(HY_QT_ACTIVE ON)
  else()
    message(WARNING
      "HY_QT=ON but Qt ${HY_QT_MIN_VERSION}+ was not found: the Qt modules are NOT built. "
      "Install Qt or pass -DHY_QT=OFF.")
  endif()
endif()

set_property(GLOBAL PROPERTY HY_FEATURE_SUMMARY "")

# hy_require_qt(<component>...): makes Qt6::<component> visible to the whole tree. Only for
# modules that exist when HY_QT_ACTIVE. GLOBAL, because targets found inside src/<module>/ would
# otherwise be invisible to sibling directories (tests, executables).
function(hy_require_qt)
  if(NOT HY_QT_ACTIVE)
    message(FATAL_ERROR "hy_require_qt(${ARGN}): Qt is off or not found; guard the module with "
                        "`if(NOT HY_QT_ACTIVE) return() endif()`.")
  endif()
  find_package(Qt6 ${HY_QT_MIN_VERSION} REQUIRED COMPONENTS ${ARGN} GLOBAL)
endfunction()

# hy_feature(<NAME> [QT <component>...] [PKGCONFIG <module-spec>...] [PACKAGE <find_package args>])
function(hy_feature name)
  cmake_parse_arguments(PARSE_ARGV 1 F "" "PACKAGE" "QT;PKGCONFIG")

  set(cache_var "HY_WITH_${name}")
  set(${cache_var} AUTO CACHE STRING "Build the ${name} feature: ON, OFF or AUTO")
  set_property(CACHE ${cache_var} PROPERTY STRINGS ON OFF AUTO)
  string(TOUPPER "${${cache_var}}" mode)
  if(NOT mode MATCHES "^(ON|OFF|AUTO)$")
    message(FATAL_ERROR "${cache_var}='${${cache_var}}': expected ON, OFF or AUTO.")
  endif()

  set(reason "")
  if(mode STREQUAL "OFF")
    set(reason "${cache_var}=OFF")
  endif()

  if(NOT reason AND F_QT)
    if(NOT HY_QT_ACTIVE)
      set(reason "needs Qt, which is off or not found")
    else()
      find_package(Qt6 ${HY_QT_MIN_VERSION} QUIET COMPONENTS ${F_QT})
      if(NOT Qt6_FOUND)
        list(JOIN F_QT " " qt_list)
        set(reason "Qt6 component(s) not found: ${qt_list}")
      endif()
    endif()
  endif()

  if(NOT reason AND F_PKGCONFIG)
    find_package(PkgConfig QUIET)
    if(NOT PkgConfig_FOUND)
      set(reason "pkg-config not found")
    else()
      pkg_check_modules(HY_PC_${name} QUIET ${F_PKGCONFIG})
      if(NOT HY_PC_${name}_FOUND)
        list(JOIN F_PKGCONFIG " " pc_list)
        set(reason "not found by pkg-config: ${pc_list}")
      endif()
    endif()
  endif()

  if(NOT reason AND F_PACKAGE)
    separate_arguments(pkg_args UNIX_COMMAND "${F_PACKAGE}")
    list(GET pkg_args 0 pkg_name)
    find_package(${pkg_args} QUIET)
    if(NOT ${pkg_name}_FOUND)
      set(reason "package not found: ${F_PACKAGE}")
    endif()
  endif()

  if(reason AND mode STREQUAL "ON")
    message(FATAL_ERROR "${cache_var}=ON but the feature is unavailable: ${reason}")
  endif()

  if(reason)
    set(HY_ENABLE_${name} FALSE PARENT_SCOPE)
    set(line "${cache_var}: disabled: ${reason}")
  else()
    set(HY_ENABLE_${name} TRUE PARENT_SCOPE)
    set(line "${cache_var}: enabled")
  endif()
  set_property(GLOBAL APPEND PROPERTY HY_FEATURE_SUMMARY "${line}")
endfunction()

function(hy_print_feature_summary)
  message(STATUS "Hydridae configuration:")
  message(STATUS "  HY_QT: ${HY_QT} (active: ${HY_QT_ACTIVE})")
  get_property(lines GLOBAL PROPERTY HY_FEATURE_SUMMARY)
  foreach(line IN LISTS lines)
    message(STATUS "  ${line}")
  endforeach()
endfunction()

# One switch per feature of the 01 §3 table. Features with several dependencies list them all.
hy_feature(BLE     QT Core Bluetooth)
hy_feature(MIDI    PKGCONFIG rtmidi)
hy_feature(SIGROK)                                   # subprocess: no link-time dependency
hy_feature(OSC     QT Core Network)
hy_feature(SERIAL  QT Core SerialPort)
hy_feature(MQTT    PKGCONFIG libmosquitto)
hy_feature(NET     QT Core Network WebSockets)
hy_feature(SCPI    QT Core Network)
hy_feature(MODBUS  PKGCONFIG libmodbus)
hy_feature(GPIO    PKGCONFIG libgpiod>=2.0)
hy_feature(CV      PKGCONFIG opencv4>=4.6 libturbojpeg libpng)
hy_feature(PYTHON  PACKAGE "Python3 3.14 COMPONENTS Development.Embed")   # pybind11 comes with M7
hy_feature(PLUGINS)                                  # dlopen: no extra dependency
