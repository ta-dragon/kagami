# docs/review/0001 の検出テスト。指摘ごとのファイルを置くだけで対象になる。
file(GLOB KAGAMI_REVIEW_TESTS CONFIGURE_DEPENDS review/*.cpp bench/*.cpp)

add_executable(kagami_tests
  ${KAGAMI_REVIEW_TESTS}
  git_env.cpp
  acceptance_test.cpp
  analysis_test.cpp
  build_test.cpp
  cli_analyze_test.cpp
  corpus_test.cpp
  cli_report_test.cpp
  cli_triage_test.cpp
  cdb_test.cpp
  capture_test.cpp
  dash_api_test.cpp
  dash_serve_test.cpp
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
  unused_test.cpp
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
  style_budget_test.cpp
  samples_test.cpp)

target_link_libraries(kagami_tests PRIVATE
  kagami_core
  GTest::gtest_main)

target_include_directories(kagami_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_dependencies(kagami_tests kagami)

target_compile_definitions(kagami_tests PRIVATE
  KAGAMI_EXE="$<TARGET_FILE:kagami>"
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

# T-71 fast acceptance bench script smoke (real OSS measurements are recorded
# separately by tools/acceptance-bench.ps1 in docs/impl/acceptance-t71.csv).
# The script runs on Windows PowerShell and on pwsh (any OS); without either the
# test is not registered.
find_program(KAGAMI_POWERSHELL NAMES powershell pwsh)
if(KAGAMI_POWERSHELL)
  add_test(NAME Acceptance.BenchSmoke
    COMMAND ${KAGAMI_POWERSHELL} -NoProfile -ExecutionPolicy Bypass -File
            ${CMAKE_SOURCE_DIR}/tools/acceptance-bench.ps1 -Fast
            -Kagami $<TARGET_FILE:kagami>
            -Out ${CMAKE_CURRENT_BINARY_DIR}/acceptance-fast.csv)
  set_tests_properties(Acceptance.BenchSmoke PROPERTIES
    PASS_REGULAR_EXPRESSION "full_limit_ms=900000")
else()
  message(STATUS "KAGAMI: PowerShell not found, Acceptance.BenchSmoke is not registered")
endif()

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

# T-59/T-62/T-63 executable dispatch: reports, gates, diff filters and usage errors.
add_test(NAME CliAnalyze.Success
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-success.json
          --format json --jobs 1)
# T-68 style-only executable smoke: symbolic checkers are excluded.
add_test(NAME CliAnalyze.StyleOnly
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-style-only.json
          --format json --jobs 1 --style-only)
set_tests_properties(CliAnalyze.StyleOnly PROPERTIES
  PASS_REGULAR_EXPRESSION "0 defects reported")
add_test(NAME CliAnalyze.UsageError
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-usage.json
          --format xml --jobs 1)
set_tests_properties(CliAnalyze.UsageError PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliAnalyze.GateFailure
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-gate-failure.json
          --format json --jobs 1 --gate-max-defects 0)
set_tests_properties(CliAnalyze.GateFailure PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliAnalyze.GateUsageError
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-gate-usage.json
          --format json --jobs 1 --gate-max-defects -2)
set_tests_properties(CliAnalyze.GateUsageError PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliAnalyze.DiffSuccess
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-diff-success.json
          --format json --jobs 1 --diff-aware main
          --diff-hunk "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/kgm_059_bad.c|3|3")
set_tests_properties(CliAnalyze.DiffSuccess PROPERTIES
  PASS_REGULAR_EXPRESSION "diff-aware: reported=1 filtered=0")
add_test(NAME CliAnalyze.DiffFunctionSuccess
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-diff-function-success.json
          --format json --jobs 1 --diff-aware-func
          --diff-function "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/kgm_059_bad.c|bad")
set_tests_properties(CliAnalyze.DiffFunctionSuccess PROPERTIES
  PASS_REGULAR_EXPRESSION "diff-aware: reported=1 filtered=0")
add_test(NAME CliAnalyze.DiffUsageError
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-diff-usage.json
          --format json --jobs 1 --diff-aware kagami-no-such-ref)
set_tests_properties(CliAnalyze.DiffUsageError PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliAnalyze.DiffFunctionUsageError
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-diff-function-usage.json
          --format json --jobs 1 --diff-aware-func)
set_tests_properties(CliAnalyze.DiffFunctionUsageError PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliCi.Github
  COMMAND kagami ci github)
set_tests_properties(CliCi.Github PROPERTIES PASS_REGULAR_EXPRESSION "GitHub Actions")
add_test(NAME CliCi.Unknown
  COMMAND kagami ci unknown)
set_tests_properties(CliCi.Unknown PROPERTIES WILL_FAIL TRUE)

# T-69 labeled corpus runner and deterministic detection/FP rate report.
add_test(NAME Corpus.RunSmoke
  COMMAND kagami corpus ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/p1/unused --jobs 1)
set_tests_properties(Corpus.RunSmoke PROPERTIES
  PASS_REGULAR_EXPRESSION "expected=3 detected=3 missed=0")

# T-67 scan-mode executable smoke: the isolated unused fixture directory.
add_test(NAME Unused.ScanSmoke
  COMMAND kagami analyze --no-store ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/p1/unused
          --out ${CMAKE_CURRENT_BINARY_DIR}/unused-scan.json
          --format json --jobs 1)
set_tests_properties(Unused.ScanSmoke PROPERTIES PASS_REGULAR_EXPRESSION "3 defects reported")

# T-65 executable serve smoke: one internal request and a usage error.
add_test(NAME Serve.Smoke
  COMMAND kagami serve --port 0 --once --request-path /rules --db :memory:)
set_tests_properties(Serve.Smoke PROPERTIES PASS_REGULAR_EXPRESSION "KAGAMI Rules")
add_test(NAME Serve.UsageError
  COMMAND kagami serve --port 70000 --once)
set_tests_properties(Serve.UsageError PROPERTIES WILL_FAIL TRUE)

# T-66 executable PATCH smoke: request body parsing and method validation.
add_test(NAME Serve.PatchSmoke
  COMMAND kagami serve --port 0 --once --method PATCH
          --request-path /api/defects/df-a --request-body "{}" --db :memory:)
set_tests_properties(Serve.PatchSmoke PROPERTIES
  PASS_REGULAR_EXPRESSION "defect id and state required")
add_test(NAME Serve.PatchMethodError
  COMMAND kagami serve --port 0 --once --method POST --request-path /)
set_tests_properties(Serve.PatchMethodError PROPERTIES WILL_FAIL TRUE)

# T-60 Store-backed command dispatch smoke tests.
add_test(NAME CliStore.ReportWithoutSnapshot
  COMMAND kagami report --db :memory: --format json
          --out ${CMAKE_CURRENT_BINARY_DIR}/cli-store-report.json)
set_tests_properties(CliStore.ReportWithoutSnapshot PROPERTIES
  PASS_REGULAR_EXPRESSION "no snapshot in the database")
add_test(NAME CliStore.SnapshotList
  COMMAND kagami snapshot list --db :memory: --json)
add_test(NAME CliStore.DiffUsageError
  COMMAND kagami diff snap-base)
set_tests_properties(CliStore.DiffUsageError PROPERTIES WILL_FAIL TRUE)

# T-61 triage / rules / config executable dispatch smoke tests.
add_test(NAME CliTriageCmd.EmptyList
  COMMAND kagami triage list --db :memory:)
add_test(NAME CliTriageCmd.SetUsageError
  COMMAND kagami triage set df-missing)
set_tests_properties(CliTriageCmd.SetUsageError PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliRulesCmd.List
  COMMAND kagami rules list --kind defect)
add_test(NAME CliRulesCmd.UsageError
  COMMAND kagami rules set KGM-LOG-001)
set_tests_properties(CliRulesCmd.UsageError PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliConfigCmd.Validate
  COMMAND kagami config validate ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/config.good.yaml)
add_test(NAME CliConfigCmd.ValidateError
  COMMAND kagami config validate ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/config.bad.yaml)
set_tests_properties(CliConfigCmd.ValidateError PROPERTIES WILL_FAIL TRUE)
add_test(NAME CliTriageCmd.Help
  COMMAND kagami triage --help)
set_tests_properties(CliTriageCmd.Help PROPERTIES
  PASS_REGULAR_EXPRESSION "kagami triage list")
add_test(NAME CliRulesCmd.ShowByName
  COMMAND kagami rules show DEAD_CODE)
set_tests_properties(CliRulesCmd.ShowByName PROPERTIES
  PASS_REGULAR_EXPRESSION "DEAD_CODE")
add_test(NAME CliConfigCmd.Show
  COMMAND kagami config show ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/config.good.yaml)
set_tests_properties(CliConfigCmd.Show PROPERTIES
  PASS_REGULAR_EXPRESSION "checkLevel: 2")