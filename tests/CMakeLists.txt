add_executable(kagami_tests
  frontend_test.cpp
  ir_test.cpp
  cfg_test.cpp)

target_link_libraries(kagami_tests PRIVATE
  kagami_core
  GTest::gtest_main)

target_compile_definitions(kagami_tests PRIVATE
  KAGAMI_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/samples")

if(KAGAMI_LIBCLANG_DLL)
  add_custom_command(TARGET kagami_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${KAGAMI_LIBCLANG_DLL} $<TARGET_FILE_DIR:kagami_tests>)
endif()

gtest_discover_tests(kagami_tests)