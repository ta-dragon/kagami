// src/kagami/checkers/taint_checkers.h — what data from outside the program
// must not reach (KGM-TNT-*), and its conversion to a size (KGM-INT-004).

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

/// A checker whose sinks are arguments of library calls.
class TaintChecker : public PathChecker {
 protected:
  TaintChecker(const char* id, const char* name)
      : PathChecker(id, name, "taint", analysis::EngineKind::Taint, 3, analysis::Impact::High) {}
};

/// KGM-TNT-001: the format of a printf-like call (CWE-134).
class FormatStringChecker final : public TaintChecker {
 public:
  FormatStringChecker() : TaintChecker("KGM-TNT-001", "FORMAT_STRING") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

/// KGM-TNT-002: command lines and programs to run (CWE-78).
class CommandInjectionChecker final : public TaintChecker {
 public:
  CommandInjectionChecker() : TaintChecker("KGM-TNT-002", "COMMAND_INJECTION") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

/// KGM-TNT-003: file names (CWE-22).
class PathTraversalChecker final : public TaintChecker {
 public:
  PathTraversalChecker() : TaintChecker("KGM-TNT-003", "PATH_TRAVERSAL") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

/// KGM-TNT-004: SQL text (CWE-89).
class SqlInjectionChecker final : public TaintChecker {
 public:
  SqlInjectionChecker() : TaintChecker("KGM-TNT-004", "SQL_INJECTION") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

/// KGM-TNT-007: LDAP search filters (CWE-90).
class LdapInjectionChecker final : public TaintChecker {
 public:
  LdapInjectionChecker() : TaintChecker("KGM-TNT-007", "LDAP_INJECTION") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

/// KGM-TNT-008: libraries to load and search paths (CWE-114, 426, 427).
class LibraryPathChecker final : public TaintChecker {
 public:
  LibraryPathChecker() : TaintChecker("KGM-TNT-008", "UNTRUSTED_LIBRARY_PATH") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

/// KGM-TNT-009: settings of the system (CWE-15).
class ConfigControlChecker final : public TaintChecker {
 public:
  ConfigControlChecker() : TaintChecker("KGM-TNT-009", "EXTERNAL_CONFIG_CONTROL") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

/// KGM-TNT-005: a length, index or text from outside that may not fit
/// (CWE-120, 125, 787).
class UntrustedCopyChecker final : public TaintChecker {
 public:
  UntrustedCopyChecker() : TaintChecker("KGM-TNT-005", "UNTRUSTED_COPY") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
  void onIndex(engine::Context&, const engine::IndexEvent&) override;
  void onDeref(engine::Context&, const engine::DerefEvent&) override;
};

/// KGM-TNT-006: an allocation of any size (CWE-770, 789; 680 when the size is
/// computed by a multiplication).
class AllocationSizeChecker final : public TaintChecker {
 public:
  AllocationSizeChecker() : TaintChecker("KGM-TNT-006", "DYNAMIC_ALLOCATION_UNBOUNDED") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
  void onSize(engine::Context&, const engine::SizeEvent&) override;
};

/// KGM-TNT-010: a number of iterations or a time nothing limits (CWE-606, 400).
class UnboundedWorkChecker final : public TaintChecker {
 public:
  UnboundedWorkChecker() : TaintChecker("KGM-TNT-010", "UNTRUSTED_LOOP_BOUND") {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
  void onOperator(engine::Context&, const engine::OperatorEvent&) override;
};

/// KGM-INT-004: a negative number used as a size (CWE-194, 195).
class SignExtensionChecker final : public PathChecker {
 public:
  SignExtensionChecker()
      : PathChecker("KGM-INT-004", "SIGN_EXTENSION", "int", analysis::EngineKind::Symbolic, 3,
                    analysis::Impact::High) {}
  void onCall(engine::Context&, const engine::CallEvent&) override;
};

} // namespace kagami::checkers
