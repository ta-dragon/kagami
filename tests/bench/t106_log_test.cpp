// T-106: `analyze --engine-log` says per line what the engine knew.

#include "checkers/engine_log.h"
#include "review/support.h"

#include <sstream>

namespace {

std::string logOf(const std::string& code) {
  TempDir tmp;
  auto parsed = frontend::ClangFrontend().parse(tmp.write("t.c", code), {});
  EXPECT_TRUE(parsed.ok) << parsed.error;
  const ir::TranslationUnit& tu = parsed.tu;
  analysis::CheckerRegistry registry;
  EXPECT_TRUE(cli::registerDefaultCheckers(registry));
  std::ostringstream log;
  analysis::DriverOptions options;
  const auto quiet = analysis::runAnalysis(tu, registry, options);
  options.observer = checkers::engineLog(log);
  const auto logged = analysis::runAnalysis(tu, registry, options);
  // Looking on changes nothing.
  EXPECT_EQ(quiet.results.size(), logged.results.size());
  for (size_t i = 0; i < quiet.results.size() && i < logged.results.size(); ++i)
    EXPECT_EQ(quiet.results[i].defects.size(), logged.results[i].defects.size());
  return log.str();
}

TEST(T106Log, SaysWhatIsUnknown) {
  const std::string log = logOf("int a[4];\n"
                                "int known(int i) { return i < 4 && i >= 0 ? a[i] : 0; }\n"
                                "int place(int i) { return a[i]; }\n"
                                "int size(int* p, int i) { return p[i]; }\n"
                                "int none(void);\n");
  EXPECT_NE(log.find("\"2\":[\"index:judged\""), std::string::npos) << log;
  EXPECT_NE(log.find("\"index:position-unknown\""), std::string::npos) << log;
  EXPECT_NE(log.find("\"index:size-unknown:variable\""), std::string::npos) << log;
  EXPECT_EQ(log.find("\"none\""), std::string::npos) << log;
}

} // namespace
