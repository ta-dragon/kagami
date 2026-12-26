// src/kagami/analysis/checker.cpp — enum strings + registry implementation.
//
// Spec trace: docs/spec/03-checkers.md §1; impl 0003 T-02.

#include "analysis/checker.h"

namespace kagami::analysis {

std::string kindToString(CheckerKind k) {
  switch (k) {
  case CheckerKind::Rule:
    return "rule";
  case CheckerKind::Metric:
    return "metric";
  case CheckerKind::Defect:
    break;
  }
  return "defect";
}

std::string engineToString(EngineKind e) {
  switch (e) {
  case EngineKind::Dataflow:
    return "dataflow";
  case EngineKind::Taint:
    return "taint";
  case EngineKind::Lint:
    return "lint";
  case EngineKind::Concurrency:
    return "concurrency";
  case EngineKind::Metric:
    return "metric";
  case EngineKind::Symbolic:
    break;
  }
  return "symbolic";
}

bool CheckerRegistry::add(std::unique_ptr<Checker> checker) {
  if (!checker)
    return false;
  const std::string& id = checker->meta().id;
  if (id.empty())
    return false;
  if (index_.count(id))
    return false; // duplicate id: reject, do not clobber
  index_[id] = owned_.size();
  owned_.push_back(std::move(checker));
  view_.push_back(owned_.back().get());
  enabled_.push_back(view_.back()->meta().defaultEnabled);
  return true;
}

const Checker* CheckerRegistry::findById(const std::string& id) const {
  auto it = index_.find(id);
  if (it == index_.end())
    return nullptr;
  return view_[it->second];
}

std::vector<Checker*> CheckerRegistry::enabled() const {
  std::vector<Checker*> out;
  out.reserve(view_.size());
  for (size_t i = 0; i < view_.size(); ++i) {
    if (enabled_[i])
      out.push_back(view_[i]);
  }
  return out;
}

bool CheckerRegistry::setEnabled(const std::string& id, bool on) {
  auto it = index_.find(id);
  if (it == index_.end())
    return false;
  enabled_[it->second] = on;
  return true;
}

} // namespace kagami::analysis
