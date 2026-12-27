// tests/dash_serve_test.cpp — kagami serve + static dashboard (T-65).

#include "dashboard/serve.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::backend;
using namespace kagami::dashboard;

namespace {

class ServeStubChecker final : public Checker {
 public:
  explicit ServeStubChecker(CheckerMeta meta) : meta_(std::move(meta)) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node&, AnalysisBudget&) override { return {}; }

 private:
  CheckerMeta meta_;
};

std::unique_ptr<Checker> makeServeStub(const std::string& id, const std::string& name,
                                       CheckerKind kind, bool enabled) {
  CheckerMeta meta;
  meta.id = id;
  meta.name = name;
  meta.kind = kind;
  meta.category = "test";
  meta.engine = EngineKind::Symbolic;
  meta.integrity = 2;
  meta.impact = Impact::Low;
  meta.defaultEnabled = enabled;
  return std::make_unique<ServeStubChecker>(std::move(meta));
}

DefectRecord makeServeDefect(const std::string& id, const std::string& impact,
                             const std::string& state) {
  DefectRecord record;
  record.id = id;
  record.snapshotId = "snap-" + id;
  record.fingerprint = "fp-" + id;
  record.checkerId = "KGM-SERVE-001";
  record.integrity = 3;
  record.impact = impact;
  record.state = state;
  record.occurrenceCount = 1;
  return record;
}

SnapshotRecord makeServeSnapshot(const std::string& id) {
  SnapshotRecord record;
  record.id = id;
  record.project = "serve-project";
  record.createdAt = "2026-12-27T00:00:00Z";
  record.captureHash = "hash-" + id;
  record.toolchain = "clang-test";
  record.statsJson = "{\"functions\":1}";
  return record;
}

ServeOptions onceOptions(const std::string& path) {
  ServeOptions options;
  options.port = 0;
  options.once = true;
  options.requestPath = path;
  return options;
}

} // namespace

TEST(Dash, Serve) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(store.insertDefect(makeServeDefect("df-a", "Low", "confirmed"))) << store.error;
  ASSERT_TRUE(store.insertDefect(makeServeDefect("df-z", "High", "new"))) << store.error;
  ASSERT_TRUE(store.insertSnapshot(makeServeSnapshot("snap-a"))) << store.error;

  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeServeStub("KGM-Z-001", "Z_RULE", CheckerKind::Defect, true)));
  ASSERT_TRUE(registry.add(makeServeStub("KGM-A-001", "A_RULE", CheckerKind::Rule, false)));

  // Static pages use the same data layer as the T-64 API and contain the
  // current records in deterministic JSON script blocks.
  auto overview = handleGet("/", store, registry);
  EXPECT_EQ(overview.httpStatus, 200);
  EXPECT_NE(overview.contentType.find("text/html"), std::string::npos);
  EXPECT_NE(overview.body.find("KAGAMI Overview"), std::string::npos);
  EXPECT_NE(overview.body.find("df-a"), std::string::npos);
  EXPECT_NE(overview.body.find("snap-a"), std::string::npos);
  EXPECT_NE(overview.body.find("KGM-Z-001"), std::string::npos);

  auto defects = handleGet("/defects", store, registry);
  EXPECT_EQ(defects.httpStatus, 200);
  EXPECT_NE(defects.body.find("KAGAMI Defects"), std::string::npos);
  EXPECT_NE(defects.body.find("df-a"), std::string::npos);

  auto detail = handleGet("/defects/df-a", store, registry);
  EXPECT_EQ(detail.httpStatus, 200);
  EXPECT_NE(detail.body.find("KAGAMI Defect Detail: df-a"), std::string::npos);
  EXPECT_NE(detail.body.find("df-a"), std::string::npos);
  auto missingDetail = handleGet("/defects/no-such", store, registry);
  EXPECT_EQ(missingDetail.httpStatus, 404);
  EXPECT_NE(missingDetail.body.find("defect not found: no-such"), std::string::npos);

  auto rules = handleGet("/rules", store, registry);
  EXPECT_EQ(rules.httpStatus, 200);
  EXPECT_NE(rules.body.find("KAGAMI Rules"), std::string::npos);
  EXPECT_NE(rules.body.find("KGM-Z-001"), std::string::npos);

  auto snapshots = handleGet("/snapshots", store, registry);
  EXPECT_EQ(snapshots.httpStatus, 200);
  EXPECT_NE(snapshots.body.find("KAGAMI Snapshots"), std::string::npos);
  EXPECT_NE(snapshots.body.find("snap-a"), std::string::npos);

  auto unknownPage = handleGet("/no-such", store, registry);
  EXPECT_EQ(unknownPage.httpStatus, 404);
  EXPECT_NE(unknownPage.body.find("unknown page: /no-such"), std::string::npos);
  auto badTarget = handleGet("rules", store, registry);
  EXPECT_EQ(badTarget.httpStatus, 400);
  EXPECT_EQ(badTarget.body, "request target must start with /");

  // The serve request core forwards API query filters and paging errors.
  auto high = handleGet("/api/defects?impact=High", store, registry);
  EXPECT_EQ(high.httpStatus, 200);
  EXPECT_EQ(high.contentType, "application/json");
  EXPECT_EQ(high.body.find("\"id\":\"df-a\""), std::string::npos);
  EXPECT_NE(high.body.find("\"id\":\"df-z\""), std::string::npos);
  auto badImpact = handleGet("/api/defects?impact=high", store, registry);
  EXPECT_EQ(badImpact.httpStatus, 400);
  EXPECT_NE(badImpact.body.find("unknown impact: high"), std::string::npos);
  auto badPaging = handleGet("/api/defects?limit=nope", store, registry);
  EXPECT_EQ(badPaging.httpStatus, 400);
  EXPECT_NE(badPaging.body.find("invalid paging value: limit"), std::string::npos);
  auto unknownQuery = handleGet("/api/defects?bogus=x", store, registry);
  EXPECT_EQ(unknownQuery.httpStatus, 400);
  EXPECT_NE(unknownQuery.body.find("unknown query parameter: bogus"), std::string::npos);
  auto unknownApi = handleGet("/api/nope", store, registry);
  EXPECT_EQ(unknownApi.httpStatus, 404);

  // Real loopback HTTP exchange in once mode: the response is a raw HTTP/1.1
  // response with status, content type, length and the current rules data.
  auto httpOptions = onceOptions("/rules");
  auto http = serve(store, registry, httpOptions);
  EXPECT_EQ(http.exitCode, 0) << http.error;
  EXPECT_NE(http.port, 0u);
  EXPECT_NE(http.output.find("HTTP/1.1 200 OK"), std::string::npos);
  EXPECT_NE(http.output.find("Content-Length:"), std::string::npos);
  EXPECT_NE(http.output.find("KAGAMI Rules"), std::string::npos);
  EXPECT_NE(http.output.find("KGM-Z-001"), std::string::npos);

  auto apiOptions = onceOptions("/api/defects?impact=High");
  auto apiHttp = serve(store, registry, apiOptions);
  EXPECT_EQ(apiHttp.exitCode, 0) << apiHttp.error;
  EXPECT_NE(apiHttp.port, 0u);
  EXPECT_NE(apiHttp.output.find("HTTP/1.1 200 OK"), std::string::npos);
  EXPECT_NE(apiHttp.output.find("application/json"), std::string::npos);
  EXPECT_NE(apiHttp.output.find("df-z"), std::string::npos);
  EXPECT_EQ(apiHttp.output.find("df-a"), std::string::npos);

  auto pagedOptions = onceOptions("/api/defects?offset=1&limit=1");
  auto pagedHttp = serve(store, registry, pagedOptions);
  EXPECT_EQ(pagedHttp.exitCode, 0) << pagedHttp.error;
  EXPECT_NE(pagedHttp.port, 0u);
  EXPECT_NE(pagedHttp.output.find("HTTP/1.1 200 OK"), std::string::npos);
  EXPECT_NE(pagedHttp.output.find("application/json"), std::string::npos);
  EXPECT_EQ(pagedHttp.output.find("df-a"), std::string::npos);
  EXPECT_NE(pagedHttp.output.find("df-z"), std::string::npos);

  auto filteredPage = handleGet("/defects?impact=High", store, registry);
  EXPECT_EQ(filteredPage.httpStatus, 200);
  EXPECT_NE(filteredPage.body.find("KAGAMI Defects"), std::string::npos);
  EXPECT_EQ(filteredPage.body.find("df-a"), std::string::npos);
  EXPECT_NE(filteredPage.body.find("df-z"), std::string::npos);

  ServeOptions badPort;
  badPort.port = 70000;
  badPort.once = true;
  auto badPortResult = serve(store, registry, badPort);
  EXPECT_EQ(badPortResult.exitCode, 3);
  EXPECT_EQ(badPortResult.error, "invalid port");

  auto badPathOptions = onceOptions("rules");
  auto badPath = serve(store, registry, badPathOptions);
  EXPECT_EQ(badPath.exitCode, 3);
  EXPECT_EQ(badPath.error, "request path must start with /");
}
