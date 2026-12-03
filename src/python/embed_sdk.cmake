# Writes OUT: a .cpp with the SDK source as a raw string (07 §1.1). Run at build time, so that a
# change of python/hydridae/__init__.py rebuilds hy::python.
# NS / HEADER: the namespace of `sdk_source()` and the header that declares it (the engine's
# hy::python by default; the editor embeds the same text for its language server).
if(NOT NS)
  set(NS "hy::python")
endif()
if(NOT HEADER)
  set(HEADER "hy/python/runtime.hpp")
endif()
file(READ "${SDK}" source)
if(source MATCHES "\\)hysdk\"")
  message(FATAL_ERROR "the SDK contains the raw-string delimiter )hysdk\"")
endif()
file(WRITE "${OUT}.tmp"
  "// Generated from python/hydridae/__init__.py by embed_sdk.cmake: do not edit.\n"
  "#include \"${HEADER}\"\n"
  "namespace ${NS} {\n"
  "std::string_view sdk_source() noexcept\n{\n"
  "    static constexpr const char text[] = R\"hysdk(${source})hysdk\";\n"
  "    return {text, sizeof(text) - 1};\n}\n"
  "} // namespace ${NS}\n")
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
