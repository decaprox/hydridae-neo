# Toolchain for the `rpi` preset (aarch64 Raspberry Pi OS).
# On an aarch64 host (building on the Pi itself) this file changes nothing. Elsewhere it selects
# the Debian cross compilers (g++-aarch64-linux-gnu) and keeps the host's x86_64 libraries out of
# every search: dependencies come from the sysroot named by the HY_AARCH64_SYSROOT environment
# variable, and without one no optional dependency is found (features report "not found").
if(NOT CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
  set(CMAKE_SYSTEM_NAME Linux)
  set(CMAKE_SYSTEM_PROCESSOR aarch64)
  set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)

  if(DEFINED ENV{HY_AARCH64_SYSROOT})
    set(sysroot "$ENV{HY_AARCH64_SYSROOT}")
    set(CMAKE_SYSROOT "${sysroot}")
    set(ENV{PKG_CONFIG_SYSROOT_DIR} "${sysroot}")
    set(ENV{PKG_CONFIG_LIBDIR}
        "${sysroot}/usr/lib/aarch64-linux-gnu/pkgconfig:${sysroot}/usr/lib/pkgconfig:${sysroot}/usr/share/pkgconfig")
  else()
    set(sysroot "/nonexistent-aarch64-sysroot")
    set(ENV{PKG_CONFIG_LIBDIR} "${sysroot}")
  endif()

  set(CMAKE_FIND_ROOT_PATH "${sysroot}")
  set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
  set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
  set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
  set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
endif()
