# Build flags shared by every target (01-architecture §7).
#
#   hy_warnings      INTERFACE target: the warning set, errors included. Link it PRIVATE from
#                    our own code only; vendored code (third_party/) must not get it and is
#                    exposed with SYSTEM include directories instead.
#   HY_SANITIZE      "address;undefined" or "thread" - applied to every target, vendored
#                    code included, because sanitizer runtimes must match across the link.
#   HY_COVERAGE      gcov/llvm-cov instrumentation.
include_guard(GLOBAL)

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
  message(FATAL_ERROR "Unsupported compiler '${CMAKE_CXX_COMPILER_ID}': use GCC or Clang.")
endif()

set(HY_SANITIZE "" CACHE STRING
    "Sanitizers, semicolon-separated: address;undefined or thread")
option(HY_COVERAGE "Instrument for code coverage" OFF)

add_library(hy_warnings INTERFACE)
target_compile_options(hy_warnings INTERFACE
  $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror>)

if(HY_SANITIZE)
  set(_hy_known_sanitizers address undefined thread)
  foreach(s IN LISTS HY_SANITIZE)
    if(NOT s IN_LIST _hy_known_sanitizers)
      message(FATAL_ERROR "HY_SANITIZE: unknown sanitizer '${s}' (known: ${_hy_known_sanitizers}).")
    endif()
  endforeach()
  if("thread" IN_LIST HY_SANITIZE AND "address" IN_LIST HY_SANITIZE)
    message(FATAL_ERROR "HY_SANITIZE: 'thread' cannot be combined with 'address'.")
  endif()
  list(JOIN HY_SANITIZE "," _hy_sanitize_arg)
  add_compile_options(-fsanitize=${_hy_sanitize_arg} -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${_hy_sanitize_arg})
  if("undefined" IN_LIST HY_SANITIZE)
    # A UB report must fail the test, not scroll past.
    add_compile_options(-fno-sanitize-recover=undefined)
  endif()
endif()

if(HY_COVERAGE)
  add_compile_options(--coverage -O0)
  add_link_options(--coverage)
endif()
