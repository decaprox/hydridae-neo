# Writes OUT: a .cpp with firmware/esp32/hyserial/hylink.h as a raw string, for the firmware the
# engine generates (hy::esp32::hylink_source()). Run at build time, so that a change of the header
# rebuilds hy::esp32.
file(READ "${SRC}" source)
if(source MATCHES "\\)hylink\"")
  message(FATAL_ERROR "hylink.h contains the raw-string delimiter )hylink\"")
endif()
file(WRITE "${OUT}.tmp"
  "// Generated from firmware/esp32/hyserial/hylink.h by embed.cmake: do not edit.\n"
  "#include \"hy/esp32/firmware.hpp\"\n"
  "namespace hy::esp32 {\n"
  "std::string_view hylink_source() noexcept\n{\n"
  "    static constexpr const char text[] = R\"hylink(${source})hylink\";\n"
  "    return {text, sizeof(text) - 1};\n}\n"
  "} // namespace hy::esp32\n")
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
