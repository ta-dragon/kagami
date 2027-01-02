if(NOT WIN32)
  find_package(Threads REQUIRED)
endif()

add_library(kagami_sqlite STATIC
  ${sqlite_amalgamation_SOURCE_DIR}/sqlite3.c)
target_include_directories(kagami_sqlite PUBLIC
  ${sqlite_amalgamation_SOURCE_DIR})
if(NOT WIN32)
  target_link_libraries(kagami_sqlite PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()

add_library(kagami_core STATIC
  kagami/analysis/anchor.cpp
  kagami/analysis/budget.cpp
  kagami/analysis/checker.cpp
  kagami/analysis/corpus.cpp
  kagami/analysis/defect.cpp
  kagami/analysis/driver.cpp
  kagami/cli/analyze.cpp
  kagami/cli/capture_command.cpp
  kagami/cli/database.cpp
  kagami/cli/git_diff.cpp
  kagami/core/path.cpp
  kagami/core/deep_stack.cpp
  kagami/core/json_reader.cpp
  kagami/cli/report.cpp
  kagami/cli/triage.cpp
  kagami/backend/determinism.cpp
  kagami/backend/incremental.cpp
  kagami/backend/parallel.cpp
  kagami/backend/fingerprint.cpp
  kagami/report/html.cpp
  kagami/report/json.cpp
  kagami/report/sarif.cpp
  kagami/backend/snapshot.cpp
  kagami/backend/suppress.cpp
  kagami/backend/store.cpp
  kagami/capture/build.cpp
  kagami/capture/cdb.cpp
  kagami/capture/command.cpp
  kagami/capture/process.cpp
  kagami/capture/capture.cpp
  kagami/capture/config.cpp
  kagami/capture/manifest.cpp
  kagami/capture/macros.cpp
  kagami/dashboard/api.cpp
  kagami/dashboard/serve.cpp
  kagami/checkers/api_call.cpp
  kagami/checkers/api_checkers.cpp
  kagami/checkers/api_crypto.cpp
  kagami/checkers/api_dangerous.cpp
  kagami/checkers/api_exception.cpp
  kagami/checkers/api_pointer.cpp
  kagami/checkers/api_return.cpp
  kagami/checkers/ast_checker.cpp
  kagami/checkers/div_by_zero.cpp
  kagami/checkers/deref_after_null.cpp
  kagami/checkers/delete_mismatch.cpp
  kagami/checkers/double_free.cpp
  kagami/checkers/invalid_free.cpp
  kagami/checkers/realloc_misuse.cpp
  kagami/checkers/forward_buffer_overflow.cpp
  kagami/checkers/backward_buffer_overflow.cpp
  kagami/checkers/buffer_access.cpp
  kagami/checkers/checked_bytes.cpp
  kagami/checkers/data_bounds.cpp
  kagami/checkers/index_checks.cpp
  kagami/checkers/buffer_contract.cpp
  kagami/checkers/compare_before_assign.cpp
  kagami/checkers/dead_code.cpp
  kagami/checkers/dead_error_check.cpp
  kagami/checkers/int_overflow.cpp
  kagami/checkers/engine_log.cpp
  kagami/checkers/leak.cpp
  kagami/checkers/null_arith.cpp
  kagami/checkers/null_assign_then_check.cpp
  kagami/checkers/list_walk.cpp
  kagami/checkers/null_forward.cpp
  kagami/checkers/null_returns.cpp
  kagami/checkers/path_checker.cpp
  kagami/checkers/path_values.cpp
  kagami/checkers/off_by_one.cpp
  kagami/checkers/resource_leak.cpp
  kagami/checkers/self_assignment.cpp
  kagami/checkers/shift_problem.cpp
  kagami/checkers/taint_checkers.cpp
  kagami/checkers/taint_values.cpp
  kagami/checkers/truncated_conversion.cpp
  kagami/checkers/uninit_member.cpp
  kagami/checkers/uninit_ptr.cpp
  kagami/checkers/uninit_scalar.cpp
  kagami/checkers/unused_function.cpp
  kagami/checkers/unused_variable.cpp
  kagami/checkers/use_after_free.cpp
  kagami/checkers/flow_util.cpp
  kagami/checkers/redundant_assignment.cpp
  kagami/checkers/switch_flow.cpp
  kagami/checkers/statement_mistakes.cpp
  kagami/checkers/endless.cpp
  kagami/checkers/reachable_assert.cpp
  kagami/checkers/lock_usage.cpp
  kagami/engine/call.cpp
  kagami/engine/bounds.cpp
  kagami/engine/buffers.cpp
  kagami/engine/eval.cpp
  kagami/engine/evidence.cpp
  kagami/engine/scope.cpp
  kagami/engine/containers.cpp
  kagami/engine/external_models.cpp
  kagami/engine/wrappers.cpp
  kagami/engine/executor.cpp
  kagami/engine/models.cpp
  kagami/engine/path_engine.cpp
  kagami/engine/members.cpp
  kagami/engine/link.cpp
  kagami/engine/pack.cpp
  kagami/engine/program.cpp
  kagami/engine/summary.cpp
  kagami/engine/semantics.cpp
  kagami/engine/strings.cpp
  kagami/engine/taint.cpp
  kagami/engine/trace.cpp
  kagami/ir/ir.cpp
  kagami/ir/ir_dump.cpp
  kagami/midend/cfg.cpp
  kagami/midend/da.cpp
  kagami/midend/defuse.cpp
  kagami/midend/int_type.cpp
  kagami/midend/range.cpp
  kagami/midend/reach.cpp
  kagami/midend/ssa.cpp
  kagami/midend/symtab.cpp
  kagami/midend/value.cpp)

target_include_directories(kagami_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/kagami
  ${CMAKE_CURRENT_BINARY_DIR}/kagami)
target_link_libraries(kagami_core PUBLIC kagami_sqlite)
if(WIN32)
  target_link_libraries(kagami_core PUBLIC ws2_32)
endif()
if(NOT WIN32)
  target_link_libraries(kagami_core PUBLIC Threads::Threads)
endif()

configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/kagami/core/version.h.in
  ${CMAKE_CURRENT_BINARY_DIR}/kagami/core/version.h)

if(KAGAMI_HAVE_LIBCLANG)
  target_sources(kagami_core PRIVATE kagami/frontend/clang_frontend.cpp)
  target_include_directories(kagami_core PUBLIC ${KAGAMI_CLANG_C_INCLUDE_DIR})
  target_link_libraries(kagami_core PUBLIC ${KAGAMI_LIBCLANG_LIBRARY})
  # libclang.dll has a C runtime of its own, which reads the environment when it
  # is loaded: load it late, after prepareLibclang() has set a variable.
  if(MSVC AND KAGAMI_LIBCLANG_DLL)
    target_link_libraries(kagami_core PUBLIC delayimp)
    target_link_options(kagami_core PUBLIC /DELAYLOAD:libclang.dll)
  endif()
  target_compile_definitions(kagami_core PUBLIC KAGAMI_HAVE_CLANG=1)
  # Outside Windows libclang resolves its built-in headers (stddef.h, ...)
  # against the working directory, so the frontend has to name them.
  if(NOT WIN32)
    string(REGEX MATCH "^[0-9]+" _kagami_major "${KAGAMI_LLVM_VERSION}")
    set(_kagami_resource_dir "")
    foreach(_dir ${KAGAMI_CLANG_C_INCLUDE_DIR}/../lib ${KAGAMI_LIBCLANG_LIBRARY}/..)
      get_filename_component(_candidate ${_dir}/clang/${_kagami_major} ABSOLUTE)
      if(NOT _kagami_resource_dir AND EXISTS ${_candidate}/include/stddef.h)
        set(_kagami_resource_dir ${_candidate})
      endif()
    endforeach()
    if(NOT _kagami_resource_dir)
      message(FATAL_ERROR "KAGAMI: Clang ${_kagami_major} built-in headers not found "
                          "next to ${KAGAMI_LIBCLANG_LIBRARY}")
    endif()
    set_source_files_properties(kagami/frontend/clang_frontend.cpp PROPERTIES
      COMPILE_DEFINITIONS "KAGAMI_CLANG_RESOURCE_DIR=\"${_kagami_resource_dir}\"")
  endif()
endif()

add_executable(kagami kagami/cli/main.cpp)
# Without the .exe suffix the program would collide with the directory that holds
# the generated headers (src/kagami in the build tree).
if(NOT WIN32)
  set_target_properties(kagami PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()
target_link_libraries(kagami PRIVATE kagami_core)
if(WIN32)
  target_link_libraries(kagami PRIVATE dbghelp)
endif()

# libclang.dll must sit next to the executables.
if(KAGAMI_LIBCLANG_DLL)
  add_custom_command(TARGET kagami POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${KAGAMI_LIBCLANG_DLL} $<TARGET_FILE_DIR:kagami>)
endif()