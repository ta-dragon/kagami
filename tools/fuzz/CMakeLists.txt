add_executable(kagami_fuzz
  fuzz_main.cpp
  fuzz_gen.cpp
  fuzz_mutate.cpp)

target_link_libraries(kagami_fuzz PRIVATE kagami_core)

if(WIN32)
  target_link_libraries(kagami_fuzz PRIVATE dbghelp)
endif()

# libclang.dll must sit next to the executable.
if(KAGAMI_LIBCLANG_DLL)
  add_custom_command(TARGET kagami_fuzz POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${KAGAMI_LIBCLANG_DLL} $<TARGET_FILE_DIR:kagami_fuzz>)
endif()