# Installation and the Debian package of the server (H-902, H-904): `hyd`, hydridae.service and
# its options (/etc/default/hydridae). The package: `cmake --build --preset rpi --target package`
# (or `cpack` in the build directory); the files are in packaging/deb/.
include_guard(GLOBAL)

if(NOT TARGET hyd)
  return()
endif()

set(_deb "${CMAKE_SOURCE_DIR}/packaging/deb")
install(TARGETS hyd RUNTIME DESTINATION bin)
install(PROGRAMS "${_deb}/hyd-service" DESTINATION lib/hydridae)
install(FILES "${_deb}/hydridae.service" DESTINATION lib/systemd/system)
install(FILES "${_deb}/hydridae.default" DESTINATION /etc/default RENAME hydridae)
install(FILES "${_deb}/README.Debian" DESTINATION share/doc/hydridae)

set(HY_PACKAGE_VERSION "${PROJECT_VERSION}" CACHE STRING
    "Version of the .deb (e.g. 0.1.0+git20261205.d12e2a6)")

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME hydridae)
set(CPACK_PACKAGE_VERSION "${HY_PACKAGE_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Hydridae engine server (hyd serve) as a systemd service")
set(CPACK_PACKAGE_CONTACT "Hydridae maintainers <hydridae@localhost>")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION science)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# setpriv (util-linux) drops to HYD_USER; systemd runs the service
set(CPACK_DEBIAN_PACKAGE_DEPENDS "util-linux, systemd")
set(CPACK_DEBIAN_PACKAGE_SUGGESTS "sigrok-cli, platformio")
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${_deb}/postinst;${_deb}/prerm;${_deb}/postrm;${_deb}/conffiles")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
# /etc/default is absolute on purpose (a conffile)
set(CPACK_WARN_ON_ABSOLUTE_INSTALL_DESTINATION OFF)
include(CPack)
