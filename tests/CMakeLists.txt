add_executable(kagami_tests
  analysis_test.cpp
  build_test.cpp
  cli_analyze_test.cpp
  cli_report_test.cpp
  cdb_test.cpp
  capture_test.cpp
  config_test.cpp
  manifest_test.cpp
  macros_test.cpp
  backward_buffer_overflow_test.cpp
  frontend_test.cpp
  ir_test.cpp
  cfg_test.cpp
  compare_before_assign_test.cpp
  da_test.cpp
  dead_code_test.cpp
  dead_error_check_test.cpp
  determinism_test.cpp
  defuse_test.cpp
  deref_after_null_test.cpp
  div_by_zero_test.cpp
  double_free_test.cpp
  forward_buffer_overflow_test.cpp
  incremental_test.cpp
  int_overflow_test.cpp
  leak_test.cpp
  null_arith_test.cpp
  null_assign_then_check_test.cpp
  null_forward_test.cpp
  null_returns_test.cpp
  off_by_one_test.cpp
  parallel_test.cpp
  range_test.cpp
  report_html_test.cpp
  report_json_test.cpp
  report_sarif_test.cpp
  resource_leak_test.cpp
  self_assignment_test.cpp
  shift_problem_test.cpp
  truncated_conversion_test.cpp
  uninit_member_test.cpp
  uninit_ptr_test.cpp
  uninit_scalar_test.cpp
  use_after_free_test.cpp
  executor_test.cpp
  reach_test.cpp
  ssa_test.cpp
  symtab_test.cpp
  value_test.cpp
  fingerprint_test.cpp
  snapshot_test.cpp
  suppress_test.cpp
  store_test.cpp
  samples_test.cpp)

target_link_libraries(kagami_tests PRIVATE
  kagami_core
  GTest::gtest_main)

target_compile_definitions(kagami_tests PRIVATE
  KAGAMI_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/samples"
  KAGAMI_P1_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/p1")

if(KAGAMI_LIBCLANG_DLL)
  add_custom_command(TARGET kagami_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${KAGAMI_LIBCLANG_DLL} $<TARGET_FILE_DIR:kagami_tests>)
endif()

gtest_discover_tests(kagami_tests
  DISCOVERY_TIMEOUT 120
  PROPERTIES TIMEOUT 3600) # sqlite3.c: 250k-line TU, Debug parse is minutes

# Fuzz harness smoke: a short seeded run must stay crash-free.
if(TARGET kagami_fuzz)
  add_test(NAME Fuzz.Smoke
    COMMAND kagami_fuzz --fuzz
            --corpus ${CMAKE_SOURCE_DIR}/samples/fuzz
            --out ${CMAKE_CURRENT_BINARY_DIR}/fuzz-smoke
            --batch-size 25 --time-limit-sec 20 --seed 20261225 --stats-every 1)
  set_tests_properties(Fuzz.Smoke PROPERTIES
    TIMEOUT 600
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

# T-59 executable dispatch: success writes a report; usage errors are nonzero.
add_test(NAME CliAnalyze.Success
  COMMAND kagami analyze ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-success.json
          --format json --jobs 1)
add_test(NAME CliAnalyze.UsageError
  COMMAND kagami analyze ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-usage.json
          --format xml --jobs 1)
set_tests_properties(CliAnalyze.UsageError PROPERTIES WILL_FAIL TRUE)

# T-60 Store-backed command dispatch smoke tests.
add_test(NAME CliStore.ReportSuccess
  COMMAND kagami report --db :memory: --format json
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-store-report.json)
add_test(NAME CliStore.SnapshotList
  COMMAND kagami snapshot list --db :memory: --json)
add_test(NAME CliStore.DiffUsageError
  COMMAND kagami diff snap-base)
set_tests_properties(CliStore.DiffUsageError PROPERTIES WILL_FAIL TRUE)