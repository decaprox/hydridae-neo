# Writes OUT: a .cpp with the SDK source as a raw string (07 §1.1). Run at build time, so that a
# change of python/hydridae/__init__.py rebuilds hy::python.
file(READ "${SDK}" source)
if(source MATCHES "\\)hysdk\"")
  message(FATAL_ERROR "the SDK contains the raw-string delimiter )hysdk\"")
endif()
file(WRITE "${OUT}.tmp"
  "// Generated from python/hydridae/__init__.py by embed_sdk.cmake: do not edit.\n"
  "#include \"hy/python/runtime.hpp\"\n"
  "namespace hy::python {\n"
  "std::string_view sdk_source() noexcept\n{\n"
  "    static constexpr const char text[] = R\"hysdk(${source})hysdk\";\n"
  "    return {text, sizeof(text) - 1};\n}\n"
  "} // namespace hy::python\n")
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
