// src/kagami/checkers/forward_buffer_overflow.cpp — KGM-BUF-001 implementation.

#include "checkers/forward_buffer_overflow.h"

#include "checkers/buffer_access.h"
#include "checkers/checked_bytes.h"
#include "checkers/data_bounds.h"
#include "checkers/index_checks.h"
#include "ir/ir_dump.h" // collectFunctions

namespace kagami::checkers {

ForwardBufferOverflowChecker::ForwardBufferOverflowChecker()
    : PathChecker("KGM-BUF-001", "FORWARD_BUFFER_OVERFLOW", "buf", analysis::EngineKind::Symbolic,
                  3, analysis::Impact::High) {}

namespace {

template <class Event>
void reportOne(engine::Context& context, const Event& event, const analysis::Defect& base) {
  const auto f = bufferFinding(context, event);
  if (f && f->kind == BufferFinding::Kind::After)
    reportBufferFinding(context, *f, base, "overflow");
}

} // namespace

void ForwardBufferOverflowChecker::onIndex(engine::Context& context,
                                           const engine::IndexEvent& event) {
  reportOne(context, event, defect(787));
}

void ForwardBufferOverflowChecker::onDeref(engine::Context& context,
                                           const engine::DerefEvent& event) {
  reportOne(context, event, defect(787));
}

void ForwardBufferOverflowChecker::onCall(engine::Context& context,
                                          const engine::CallEvent& event) {
  reportOne(context, event, defect(787));
}

std::vector<analysis::AnalysisResult>
ForwardBufferOverflowChecker::analyzeTranslationUnit(const ir::TranslationUnit& tu,
                                                     analysis::AnalysisBudget&) {
  std::vector<analysis::AnalysisResult> out;
  // As for the other whole-unit passes: after a compile error the IR may lack
  // statements, a check among them.
  for (const ir::Diagnostic& d : tu.diagnostics) {
    if (d.severity == ir::Diagnostic::Severity::Fatal)
      return out;
  }
  const std::vector<ir::Node*> functions = ir::collectFunctions(tu);
  const ReadSizes helpers = readSizes(functions);
  const std::map<int, engine::IndexFact> indexes = engine::indexFacts(tu, functions);
  for (const ir::Node* fn : functions) {
    if (!fn || fn->isSystemHeader)
      continue;
    const bool broken =
        std::any_of(tu.diagnostics.begin(), tu.diagnostics.end(), [&](const ir::Diagnostic& d) {
          return d.severity == ir::Diagnostic::Severity::Error && d.loc.file == fn->loc.file &&
                 fn->loc.offset <= d.loc.offset && d.loc.offset <= fn->endOffset;
        });
    if (broken)
      continue;
    analysis::AnalysisResult result;
    result.function = fn->name;
    result.file = fn->loc.file;
    for (const ShortCheck& s : readsPastChecks(*fn, helpers)) {
      analysis::Defect d = defect(125);
      d.integrity = 2;
      d.location = {s.read.file, static_cast<int>(s.read.line), static_cast<int>(s.read.col)};
      d.function = fn->name;
      const std::string line = std::to_string(s.check.line);
      const std::string read = "'" + s.pointer + "' is read";
      const std::string upTo = " up to byte " + std::to_string(s.needed);
      const std::string covers = " covers " + std::to_string(s.checked) + " bytes";
      switch (s.why) {
      case ShortCheck::Why::PastCheck:
        d.notes.push_back(read + upTo + ", but the check at line " + line + covers);
        break;
      case ShortCheck::Why::BeforeCheck:
        d.notes.push_back(read + upTo + " before the check at line " + line + ", which" + covers);
        break;
      case ShortCheck::Why::AfterLoop:
        d.notes.push_back(read + " after the loop at line " + line +
                          ", which may have stopped at the end of the buffer");
        break;
      case ShortCheck::Why::BeforeBound:
        d.notes.push_back(read + " before the condition at line " + line +
                          " tests that it is inside the buffer");
        break;
      case ShortCheck::Why::UnboundedScan:
        d.notes.push_back("the loop at line " + line + " moves '" + s.pointer +
                          "' on until the content stops it; nothing keeps it inside the buffer");
        break;
      }
      analysis::DefectEvent e;
      e.kind = "flow";
      e.symbol = s.pointer;
      e.loc = d.location;
      d.events.push_back(std::move(e));
      result.defects.push_back(std::move(d));
    }
    for (const OpenIndex& open : openIndexes(tu, *fn, indexes)) {
      analysis::Defect d = defect(open.write ? 787 : 125);
      d.taxonomy.cwe.push_back(129);
      d.integrity = 2;
      const ir::SourceLocation& at = open.subscript->loc;
      d.location = {at.file, static_cast<int>(at.line), static_cast<int>(at.col)};
      d.function = fn->name;
      d.notes.push_back(open.detail);
      analysis::DefectEvent e;
      e.kind = "sink";
      e.symbol = open.index;
      e.loc = d.location;
      d.events.push_back(std::move(e));
      result.defects.push_back(std::move(d));
    }
    if (!result.defects.empty())
      out.push_back(std::move(result));
  }
  // T-102: tested only after the access.
  for (auto& r : indexMistakes(tu, IndexRule::After, defect(787)))
    out.push_back(std::move(r));
  return out;
}

} // namespace kagami::checkers
