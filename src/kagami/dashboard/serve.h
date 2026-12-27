// src/kagami/dashboard/serve.h — kagami serve + static dashboard (T-65).
//
// Spec trace: docs/spec/04-interfaces.md §1.5/§6.1/§6.2;
// docs/impl/0003 T-65 (depends T-64).
//
// v0 approach: a loopback HTTP/1.1 server over the T-64 endpoint cores.
//   - handleGet/handleRequest are the testable request cores for static pages
//     and /api routes. T-66 adds PATCH /api/defects/{id} for triage sync.
//   - Static v0 pages are Overview, Defects, Defect Detail, Rules and
//     Snapshots. They embed deterministic JSON data from the same Store and
//     CheckerRegistry used by the API; rich events/PACK/metrics land later.
//   - serve listens on 127.0.0.1 and handles requests sequentially with
//     Connection: close. Port 0 selects an ephemeral port for tests.
//   - ServeOptions.once performs one internal HTTP request and exits; normal
//     mode keeps accepting requests. snapshotId is a v0 label only.
//   - ServeResult.exitCode is 0 after an HTTP exchange, 2 for socket errors,
//     3 for usage errors. The raw HTTP response is returned in once mode.

#pragma once

#include "dashboard/api.h"

#include <string>

namespace kagami::dashboard {

struct HttpResult {
  int httpStatus = 200;
  std::string contentType; ///< text/html or application/json
  std::string body;
  std::string error;
};

HttpResult handleGet(const std::string& target, backend::Store& store,
                     analysis::CheckerRegistry& registry);

HttpResult handleRequest(const std::string& method, const std::string& target,
                         const std::string& body, backend::Store& store,
                         analysis::CheckerRegistry& registry);

struct ServeOptions {
  std::string snapshotId;        ///< v0 label only; snapshot selection lands later
  unsigned port = 8710;          ///< 0 = ephemeral port for tests
  bool openBrowser = false;      ///< platform browser launch where available
  bool once = false;             ///< internal one-request smoke, then exit
  std::string method = "GET";    ///< once-mode GET or PATCH
  std::string requestBody;       ///< once-mode PATCH JSON body
  std::string requestPath = "/"; ///< once-mode request target
};

struct ServeResult {
  int exitCode = 0;   ///< 0 HTTP exchange, 2 socket error, 3 usage error
  unsigned port = 0;  ///< actual ephemeral port in once mode
  std::string output; ///< raw HTTP response in once mode
  std::string error;
};

ServeResult serve(backend::Store& store, analysis::CheckerRegistry& registry,
                  const ServeOptions& options);

} // namespace kagami::dashboard
