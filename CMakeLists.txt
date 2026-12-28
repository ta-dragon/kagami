cmake_minimum_required(VERSION 3.26)

project(kagami
  VERSION 0.1.0
  DESCRIPTION "KAGAMI - C/C++ static analysis tool (Phase 0 spike)"
  LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

include(cmake/Versions.cmake)

# Discover gtest cases when ctest runs, not at build time, so that samples
# fetched after the build are still picked up.
set(CMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)

# Source files are UTF-8 (with Japanese comments in docs/specs).
if(MSVC)
  add_compile_options(/utf-8)
  # Deep AST recursion (frontend lowering) overflows the 1 MB default stack
  # on large TUs (sqlite3.c amalgamation). Give executables a 16 MB stack.
  add_link_options("/STACK:16777216")
endif()

# ---------------------------------------------------------------------------
# LLVM / libclang (frontend backend)
#
# Phase 0 uses the libclang C API (CXCursor-based lowering). See
# docs/impl/0001-frontend-backend-libclang-capi.md.
# ---------------------------------------------------------------------------
set(KAGAMI_LLVM_ROOT "$ENV{KAGAMI_LLVM_ROOT}" CACHE PATH
    "LLVM installation root containing libclang")

# Default locations, searched after KAGAMI_LLVM_ROOT.
string(REGEX MATCH "^[0-9]+" _kagami_llvm_major "${KAGAMI_LLVM_VERSION}")
set(_kagami_llvm_defaults
  "C:/Program Files/LLVM"
  "/usr/lib/llvm-${_kagami_llvm_major}")
list(TRANSFORM _kagami_llvm_defaults APPEND /include OUTPUT_VARIABLE _kagami_llvm_include)
list(TRANSFORM _kagami_llvm_defaults APPEND /lib OUTPUT_VARIABLE _kagami_llvm_lib)
list(TRANSFORM _kagami_llvm_defaults APPEND /bin OUTPUT_VARIABLE _kagami_llvm_bin)

find_path(KAGAMI_CLANG_C_INCLUDE_DIR
  NAMES clang-c/Index.h
  HINTS ${KAGAMI_LLVM_ROOT}/include
  PATHS ${_kagami_llvm_include})

find_library(KAGAMI_LIBCLANG_LIBRARY
  NAMES libclang clang
  HINTS ${KAGAMI_LLVM_ROOT}/lib
  PATHS ${_kagami_llvm_lib})

# Windows also needs the DLL (copied next to the executables). Elsewhere the
# shared library found above is all there is.
set(KAGAMI_HAVE_LIBCLANG FALSE)
if(WIN32)
  find_file(KAGAMI_LIBCLANG_DLL
    NAMES libclang.dll
    HINTS ${KAGAMI_LLVM_ROOT}/bin
    PATHS ${_kagami_llvm_bin})
  if(KAGAMI_CLANG_C_INCLUDE_DIR AND KAGAMI_LIBCLANG_LIBRARY AND KAGAMI_LIBCLANG_DLL)
    set(KAGAMI_HAVE_LIBCLANG TRUE)
  endif()
elseif(KAGAMI_CLANG_C_INCLUDE_DIR AND KAGAMI_LIBCLANG_LIBRARY)
  set(KAGAMI_HAVE_LIBCLANG TRUE)
endif()

if(KAGAMI_HAVE_LIBCLANG)
  message(STATUS "KAGAMI: libclang found")
  message(STATUS "  include: ${KAGAMI_CLANG_C_INCLUDE_DIR}")
  message(STATUS "  library: ${KAGAMI_LIBCLANG_LIBRARY}")
  if(WIN32)
    message(STATUS "  dll:     ${KAGAMI_LIBCLANG_DLL}")
  endif()
  find_program(KAGAMI_CLANG_EXE NAMES clang
    HINTS ${KAGAMI_CLANG_C_INCLUDE_DIR}/../bin NO_DEFAULT_PATH)
  if(KAGAMI_CLANG_EXE)
    execute_process(COMMAND ${KAGAMI_CLANG_EXE} --version
      OUTPUT_VARIABLE _kagami_clang_version)
    string(FIND "${_kagami_clang_version}" "version ${KAGAMI_LLVM_VERSION}" _kagami_pin)
    if(_kagami_pin EQUAL -1)
      message(WARNING
        "KAGAMI: LLVM ${KAGAMI_LLVM_VERSION} is pinned (cmake/Versions.cmake), "
        "found: ${_kagami_clang_version}")
    endif()
  endif()
else()
  message(WARNING
    "KAGAMI: libclang not fully found "
    "(include='${KAGAMI_CLANG_C_INCLUDE_DIR}', "
    "library='${KAGAMI_LIBCLANG_LIBRARY}', dll='${KAGAMI_LIBCLANG_DLL}'). "
    "Set -DKAGAMI_LLVM_ROOT=<LLVM install root>. Frontend will be disabled.")
endif()

# ---------------------------------------------------------------------------
# SQLite: a product dependency (result store), fetched from sqlite.org with a
# pinned hash. samples/external/ is only ever analysis input.
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(sqlite_amalgamation
  URL https://www.sqlite.org/${KAGAMI_SQLITE_YEAR}/sqlite-amalgamation-${KAGAMI_SQLITE_NUMBER}.zip
  URL_HASH SHA256=${KAGAMI_SQLITE_SHA256}
  DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
FetchContent_MakeAvailable(sqlite_amalgamation)

# ---------------------------------------------------------------------------
# GoogleTest
# ---------------------------------------------------------------------------
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.16.0.tar.gz)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)
enable_testing()

add_subdirectory(src)
add_subdirectory(tools/fuzz) # before tests: Fuzz.Smoke checks TARGET kagami_fuzz
add_subdirectory(tests)

# `kagami version` reports the pinned dependency versions.
add_test(NAME Cli.Version COMMAND kagami version)
string(REPLACE "." "[.]" _kagami_sqlite_re "${KAGAMI_SQLITE_VERSION}")
set_tests_properties(Cli.Version PROPERTIES
  PASS_REGULAR_EXPRESSION "LLVM: clang version [0-9].*SQLite: ${_kagami_sqlite_re}")
