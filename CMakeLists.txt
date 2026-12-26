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
set(KAGAMI_LLVM_ROOT "" CACHE PATH "LLVM installation root containing libclang")

find_path(KAGAMI_CLANG_C_INCLUDE_DIR
  NAMES clang-c/Index.h
  HINTS ${KAGAMI_LLVM_ROOT}/include
  PATHS "C:/Program Files/LLVM/include")

find_library(KAGAMI_LIBCLANG_LIBRARY
  NAMES libclang clang
  HINTS ${KAGAMI_LLVM_ROOT}/lib
  PATHS "C:/Program Files/LLVM/lib")

find_file(KAGAMI_LIBCLANG_DLL
  NAMES libclang.dll
  HINTS ${KAGAMI_LLVM_ROOT}/bin
  PATHS "C:/Program Files/LLVM/bin")

if(KAGAMI_CLANG_C_INCLUDE_DIR AND KAGAMI_LIBCLANG_LIBRARY AND KAGAMI_LIBCLANG_DLL)
  message(STATUS "KAGAMI: libclang found")
  message(STATUS "  include: ${KAGAMI_CLANG_C_INCLUDE_DIR}")
  message(STATUS "  library: ${KAGAMI_LIBCLANG_LIBRARY}")
  message(STATUS "  dll:     ${KAGAMI_LIBCLANG_DLL}")
else()
  message(WARNING
    "KAGAMI: libclang not fully found "
    "(include='${KAGAMI_CLANG_C_INCLUDE_DIR}', "
    "library='${KAGAMI_LIBCLANG_LIBRARY}', dll='${KAGAMI_LIBCLANG_DLL}'). "
    "Set -DKAGAMI_LLVM_ROOT=<LLVM install root>. Frontend will be disabled.")
endif()

# ---------------------------------------------------------------------------
# GoogleTest
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.16.0.tar.gz)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)
enable_testing()

add_subdirectory(src)
add_subdirectory(tools/fuzz) # before tests: Fuzz.Smoke checks TARGET kagami_fuzz
add_subdirectory(tests)