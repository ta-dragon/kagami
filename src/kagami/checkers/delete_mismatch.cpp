// src/kagami/checkers/delete_mismatch.cpp — KGM-MEM-006 implementation.

#include "checkers/delete_mismatch.h"

#include <string>

namespace kagami::checkers {

DeleteMismatchChecker::DeleteMismatchChecker()
    : PathChecker("KGM-MEM-006", "DELETE_MISMATCH", "mem", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::High) {}

void DeleteMismatchChecker::onRelease(engine::Context& context, const engine::ReleaseEvent& event) {
  const engine::Family made = event.before.family;
  if (event.before.status != engine::Object::Status::Allocated || made == engine::Family::None ||
      made == event.family)
    return;
  static constexpr const char* kMade[] = {"",      "malloc", "new",     "new[]", "fopen",
                                          "popen", "open",   "opendir", "mmap",  "alloca"};
  static constexpr const char* kReleased[] = {"",       "free",  "delete",   "delete[]", "fclose",
                                              "pclose", "close", "closedir", "munmap",   ""};
  const std::string token = context.token(event.target);
  engine::Context::Report r;
  r.defect = defect(762, "MEM51-CPP");
  if (engine::isResource(made) || engine::isResource(event.family))
    r.defect.taxonomy.cwe.push_back(404); // an improper shutdown as well
  r.defect.notes.push_back("'" + event.name + "' from " + kMade[static_cast<int>(made)] +
                           " released with " + kReleased[static_cast<int>(event.family)]);
  r.sink = event.node;
  r.cause = event.before.allocNode;
  r.eventKind = "mismatch";
  r.symbol = event.name;
  r.value = token;
  r.region = event.target;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
