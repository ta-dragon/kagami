// tests/dash_serve_test.cpp — kagami serve + static dashboard (T-65).

#include "cli/triage.h"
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
  ASSERT_TRUE(store.ensureSnapshot("snap-df-a")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeServeDefect("df-a", "Low", "confirmed"))) << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-z")) << store.error;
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

TEST(Dash, Triage) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-a")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeServeDefect("df-a", "Low", "new"))) << store.error;
  CheckerRegistry registry;

  // CLI -> API: the CLI transaction is visible through the API and its log
  // retains the CLI actor rather than being rewritten by the API.
  cli::TriageOptions cliSet;
  cliSet.command = "set";
  cliSet.selector = "df-a";
  cliSet.state = "confirmed";
  cliSet.comment = "cli review";
  auto cliResult = cli::triage(store, cliSet);
  EXPECT_EQ(cliResult.exitCode, 0) << cliResult.error;
  auto rows = store.listDefects();
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].state, "confirmed");
  auto logs = store.listTriageLogs();
  ASSERT_EQ(logs.size(), 1u) << store.error;
  EXPECT_EQ(logs[0].actor, "cli");
  EXPECT_EQ(logs[0].toState, "confirmed");
  EXPECT_TRUE(logs[0].at.empty());

  ApiOptions patch;
  patch.method = "PATCH";
  patch.path = "/api/defects/df-a";
  patch.state = "fixed";
  patch.comment = "api review";
  patch.expires = "2027-01-01";
  auto apiPatch = api(store, registry, patch);
  EXPECT_EQ(apiPatch.exitCode, 0) << apiPatch.error;
  EXPECT_EQ(apiPatch.httpStatus, 200);
  EXPECT_NE(apiPatch.output.find("\"state\":\"fixed\""), std::string::npos);
  rows = store.listDefects();
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].state, "fixed");
  logs = store.listTriageLogs();
  ASSERT_EQ(logs.size(), 2u) << store.error;
  bool foundApiLog = false;
  for (const TriageRecord& log : logs) {
    if (log.actor == "api") {
      foundApiLog = true;
      EXPECT_EQ(log.defectId, "df-a");
      EXPECT_EQ(log.toState, "fixed");
      EXPECT_NE(log.comment.find("api review"), std::string::npos);
      EXPECT_NE(log.comment.find("expires=2027-01-01"), std::string::npos);
      EXPECT_TRUE(log.at.empty());
    }
  }
  EXPECT_TRUE(foundApiLog);

  // API -> CLI: a CLI list sees the state written by the API PATCH.
  auto apiGet = handleGet("/api/defects?state=fixed", store, registry);
  EXPECT_EQ(apiGet.httpStatus, 200);
  EXPECT_NE(apiGet.body.find("\"id\":\"df-a\""), std::string::npos);
  cli::TriageOptions cliList;
  cliList.command = "list";
  cliList.state = "fixed";
  auto cliListResult = cli::triage(store, cliList);
  EXPECT_EQ(cliListResult.exitCode, 0) << cliListResult.error;
  EXPECT_NE(cliListResult.output.find("df-a"), std::string::npos);

  // CLI -> API again: a second CLI transition is visible through the API.
  cliSet.state = "deferred";
  cliSet.comment = "cli again";
  auto cliAgain = cli::triage(store, cliSet);
  EXPECT_EQ(cliAgain.exitCode, 0) << cliAgain.error;
  auto deferredGet = handleGet("/api/defects?state=deferred", store, registry);
  EXPECT_EQ(deferredGet.httpStatus, 200);
  EXPECT_NE(deferredGet.body.find("\"id\":\"df-a\""), std::string::npos);

  // Real HTTP PATCH: the request body is parsed, the shared triage transaction
  // runs with actor=api, and both CLI and API observe the resulting state.
  ServeOptions httpOptions = onceOptions("/api/defects/df-a");
  httpOptions.method = "PATCH";
  httpOptions.requestBody = R"({"state":"fp","comment":"http api","expires":"2027-02-01"})";
  auto httpPatch = serve(store, registry, httpOptions);
  EXPECT_EQ(httpPatch.exitCode, 0) << httpPatch.error;
  EXPECT_NE(httpPatch.port, 0u);
  EXPECT_NE(httpPatch.output.find("HTTP/1.1 200 OK"), std::string::npos);
  EXPECT_NE(httpPatch.output.find("application/json"), std::string::npos);
  EXPECT_NE(httpPatch.output.find("\"state\":\"fp\""), std::string::npos);
  rows = store.listDefects();
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].state, "fp");
  auto fpGet = handleGet("/api/defects?state=fp", store, registry);
  EXPECT_EQ(fpGet.httpStatus, 200);
  EXPECT_NE(fpGet.body.find("\"id\":\"df-a\""), std::string::npos);
  cliList.state = "fp";
  auto cliFp = cli::triage(store, cliList);
  EXPECT_EQ(cliFp.exitCode, 0) << cliFp.error;
  EXPECT_NE(cliFp.output.find("df-a"), std::string::npos);
  logs = store.listTriageLogs();
  ASSERT_EQ(logs.size(), 4u) << store.error;
  bool foundHttpApiLog = false;
  for (const TriageRecord& log : logs) {
    if (log.actor == "api" && log.toState == "fp") {
      foundHttpApiLog = true;
      EXPECT_NE(log.comment.find("http api"), std::string::npos);
      EXPECT_NE(log.comment.find("expires=2027-02-01"), std::string::npos);
      EXPECT_TRUE(log.at.empty());
    }
  }
  EXPECT_TRUE(foundHttpApiLog);

  // PATCH validation and HTTP mapping errors.
  ApiOptions badPatch = patch;
  badPatch.state = "bogus";
  auto badPatchResult = api(store, registry, badPatch);
  EXPECT_EQ(badPatchResult.exitCode, 3);
  EXPECT_EQ(badPatchResult.httpStatus, 400);
  EXPECT_EQ(badPatchResult.error, "unknown state: bogus");

  ApiOptions missingState;
  missingState.method = "PATCH";
  missingState.path = "/api/defects/df-a";
  auto missingStateResult = api(store, registry, missingState);
  EXPECT_EQ(missingStateResult.exitCode, 3);
  EXPECT_EQ(missingStateResult.httpStatus, 400);
  EXPECT_EQ(missingStateResult.error, "defect id and state required");

  ApiOptions missingId;
  missingId.method = "PATCH";
  missingId.path = "/api/defects/";
  missingId.state = "fixed";
  auto missingIdResult = api(store, registry, missingId);
  EXPECT_EQ(missingIdResult.exitCode, 3);
  EXPECT_EQ(missingIdResult.httpStatus, 400);
  EXPECT_EQ(missingIdResult.error, "defect id required");

  ApiOptions notFound = patch;
  notFound.path = "/api/defects/no-such";
  auto notFoundResult = api(store, registry, notFound);
  EXPECT_EQ(notFoundResult.exitCode, 3);
  EXPECT_EQ(notFoundResult.httpStatus, 404);
  EXPECT_NE(notFoundResult.error.find("defect not found"), std::string::npos);

  Store closed;
  auto closedPatch = api(closed, registry, patch);
  EXPECT_EQ(closedPatch.exitCode, 2);
  EXPECT_EQ(closedPatch.httpStatus, 500);
  EXPECT_NE(closedPatch.error.find("not open"), std::string::npos);

  auto invalidBody = handleRequest("PATCH", "/api/defects/df-a", "not json", store, registry);
  EXPECT_EQ(invalidBody.httpStatus, 400);
  EXPECT_EQ(invalidBody.body, "invalid PATCH body");
  auto unknownField = handleRequest("PATCH", "/api/defects/df-a",
                                    R"({"state":"fixed","other":"x"})", store, registry);
  EXPECT_EQ(unknownField.httpStatus, 400);
  EXPECT_NE(unknownField.body.find("unknown PATCH field: other"), std::string::npos);
  auto emptyBody = handleRequest("PATCH", "/api/defects/df-a", "{}", store, registry);
  EXPECT_EQ(emptyBody.httpStatus, 400);
  EXPECT_EQ(emptyBody.body, "defect id and state required");
  auto badMethod = handleRequest("POST", "/api/defects/df-a", "", store, registry);
  EXPECT_EQ(badMethod.httpStatus, 400);
  EXPECT_EQ(badMethod.body, "only GET and PATCH are supported in v0");
}
