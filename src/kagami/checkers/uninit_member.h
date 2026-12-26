// src/kagami/checkers/uninit_member.h — KGM-UNINIT-003 UNINIT_MEMBER.
//
// Spec trace: docs/spec/03-checkers.md (uninit category); docs/impl/0003
// T-41.
//
// v0 approach: per-variable member initialization maps (statement-
// order walk; T-29/T-11 lineage, member granularity):
//   - `struct P p;` (Record-typed Var, no initializer) → tracked
//     with an EMPTY member set (all members uninitialized).
//   - `struct P p = {…};` (InitList) → fully initialized (any
//     initializer counts; positional precision lands later).
//   - `struct P q = p;` / `q = p;` → copy semantics (full → full,
//     partial → copy the set).
//   - `p.a = 5;` (MemberRef LHS) → member "a" initialized.
//   - Parameters → fully initialized (assumed; caller passes a
//     value).
//   - MemberRef READ (`p.a` in an expression) with the base tracked,
//     not fully initialized, and the member absent →
//     UNINIT_MEMBER at the member reference. Dedup per
//     (variable, member).
//
// Overlap (documented): T-29 (UNINIT_SCALAR) also reports the base
// DeclRef read — distinct granularity (scalar vs member), pinned in
// tests.
//
// v0 limitations: no record field registry (a member absent from the
// map counts as uninitialized — sound: only tracked bases checked);
// direct `p.a` bases only (nested `p.a.b` later); InitList treated
// as full. Integrity 3, CWE-457, engine Dataflow. "decl"/"assign"/
// "uninit" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class UninitMemberChecker final : public analysis::Checker {
 public:
  UninitMemberChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers