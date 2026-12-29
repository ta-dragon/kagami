// src/kagami/dashboard/serve.cpp — kagami serve + static dashboard (T-65).

#include "dashboard/serve.h"

#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace kagami::dashboard {

namespace {

HttpResult failure(int status, const std::string& message) {
  HttpResult out;
  out.httpStatus = status;
  out.contentType = "text/plain; charset=utf-8";
  out.body = message;
  out.error = message;
  return out;
}

void replaceAll(std::string& text, const std::string& from, const std::string& to) {
  size_t position = 0;
  while ((position = text.find(from, position)) != std::string::npos) {
    text.replace(position, from.size(), to);
    position += to.size();
  }
}

std::string htmlEscape(std::string text) {
  replaceAll(text, "&", "&amp;");
  replaceAll(text, "<", "&lt;");
  replaceAll(text, ">", "&gt;");
  replaceAll(text, "\"", "&quot;");
  return text;
}

std::string scriptJson(std::string json) {
  // Keep JSON data inside a script element without allowing </script> to
  // terminate it early. Unicode escapes are deterministic and JSON-valid.
  replaceAll(json, "&", "\\u0026");
  replaceAll(json, "<", "\\u003c");
  replaceAll(json, ">", "\\u003e");
  return json;
}

HttpResult htmlPage(const std::string& title, const std::string& dataId, const std::string& json) {
  HttpResult out;
  out.contentType = "text/html; charset=utf-8";
  out.body = "<!doctype html>\n<html><head><meta charset=\"utf-8\"><title>" + htmlEscape(title) +
             "</title></head><body><h1>" + htmlEscape(title) +
             "</h1><nav><a href=\"/overview\">Overview</a> | "
             "<a href=\"/defects\">Defects</a> | <a href=\"/rules\">Rules</a> | "
             "<a href=\"/snapshots\">Snapshots</a></nav>"
             "<script type=\"application/json\" id=\"" +
             dataId + "\">" + scriptJson(json) + "</script></body></html>\n";
  return out;
}

bool parseSizeValue(const std::string& text, size_t& value) {
  if (text.empty())
    return false;
  errno = 0;
  char* end = nullptr;
  const unsigned long long parsed = std::strtoull(text.c_str(), &end, 10);
  if (errno == ERANGE || end == text.c_str() || !end || *end != '\0' ||
      parsed > (std::numeric_limits<size_t>::max)())
    return false;
  value = static_cast<size_t>(parsed);
  return true;
}

bool parseQuery(const std::string& query, ApiOptions& options, std::string& error) {
  if (query.empty())
    return true;
  size_t position = 0;
  while (position < query.size()) {
    const size_t ampersand = query.find('&', position);
    const std::string item = query.substr(
        position, ampersand == std::string::npos ? std::string::npos : ampersand - position);
    position = ampersand == std::string::npos ? query.size() : ampersand + 1;
    if (item.empty()) {
      error = "invalid query";
      return false;
    }
    const size_t equal = item.find('=');
    if (equal == std::string::npos || equal == 0) {
      error = "invalid query parameter: " + item;
      return false;
    }
    const std::string key = item.substr(0, equal);
    const std::string value = item.substr(equal + 1);
    if (key == "impact")
      options.impact = value;
    else if (key == "state")
      options.state = value;
    else if (key == "checker")
      options.checker = value;
    else if (key == "pack")
      options.pack = value;
    else if (key == "file")
      options.file = value;
    else if (key == "cwe")
      options.cwe = value;
    else if (key == "q")
      options.q = value;
    else if (key == "offset" || key == "limit") {
      size_t parsed = 0;
      if (!parseSizeValue(value, parsed)) {
        error = "invalid paging value: " + key;
        return false;
      }
      if (key == "offset")
        options.offset = parsed;
      else
        options.limit = parsed;
    } else {
      error = "unknown query parameter: " + key;
      return false;
    }
  }
  return true;
}

void skipJsonWhitespace(const std::string& text, size_t& position) {
  while (position < text.size()) {
    const char c = text[position];
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
      break;
    ++position;
  }
}

int hexDigit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

bool parseJsonString(const std::string& text, size_t& position, std::string& value) {
  skipJsonWhitespace(text, position);
  if (position >= text.size() || text[position] != '"')
    return false;
  ++position;
  value.clear();
  while (position < text.size()) {
    const char c = text[position++];
    if (c == '"')
      return true;
    if (c != '\\') {
      value += c;
      continue;
    }
    if (position >= text.size())
      return false;
    const char escape = text[position++];
    switch (escape) {
    case '"':
      value += '"';
      break;
    case '\\':
      value += '\\';
      break;
    case '/':
      value += '/';
      break;
    case 'b':
      value += '\b';
      break;
    case 'f':
      value += '\f';
      break;
    case 'n':
      value += '\n';
      break;
    case 'r':
      value += '\r';
      break;
    case 't':
      value += '\t';
      break;
    case 'u': {
      if (position + 4 > text.size())
        return false;
      unsigned code = 0;
      for (int i = 0; i < 4; ++i) {
        const int digit = hexDigit(text[position++]);
        if (digit < 0)
          return false;
        code = code * 16 + static_cast<unsigned>(digit);
      }
      if (code <= 0x7f)
        value += static_cast<char>(code);
      else
        value += '?'; // v0 JSON string subset is ASCII
      break;
    }
    default:
      return false;
    }
  }
  return false;
}

bool parsePatchBody(const std::string& body, ApiOptions& options, std::string& error) {
  size_t position = 0;
  skipJsonWhitespace(body, position);
  if (position >= body.size() || body[position] != '{') {
    error = "invalid PATCH body";
    return false;
  }
  ++position;
  skipJsonWhitespace(body, position);
  if (position < body.size() && body[position] == '}') {
    ++position;
    skipJsonWhitespace(body, position);
    if (position == body.size())
      return true; // api reports the required state error
    error = "invalid PATCH body";
    return false;
  }

  for (;;) {
    std::string key;
    if (!parseJsonString(body, position, key)) {
      error = "invalid PATCH body";
      return false;
    }
    skipJsonWhitespace(body, position);
    if (position >= body.size() || body[position] != ':') {
      error = "invalid PATCH body";
      return false;
    }
    ++position;
    std::string value;
    if (!parseJsonString(body, position, value)) {
      error = "invalid PATCH body";
      return false;
    }
    if (key == "state")
      options.state = value;
    else if (key == "comment")
      options.comment = value;
    else if (key == "expires")
      options.expires = value;
    else {
      error = "unknown PATCH field: " + key;
      return false;
    }
    skipJsonWhitespace(body, position);
    if (position >= body.size()) {
      error = "invalid PATCH body";
      return false;
    }
    if (body[position] == ',') {
      ++position;
      continue;
    }
    if (body[position] != '}') {
      error = "invalid PATCH body";
      return false;
    }
    ++position;
    skipJsonWhitespace(body, position);
    if (position == body.size())
      return true;
    error = "invalid PATCH body";
    return false;
  }
}

HttpResult apiResultHttp(const ApiResult& result) {
  HttpResult out;
  out.httpStatus = result.httpStatus;
  if (result.exitCode == 0) {
    out.contentType = "application/json";
    out.body = result.output;
  } else {
    out.contentType = "text/plain; charset=utf-8";
    out.body = result.error;
    out.error = result.error;
  }
  return out;
}

HttpResult apiHttp(const std::string& path, const std::string& query, backend::Store& store,
                   analysis::CheckerRegistry& registry) {
  ApiOptions options;
  options.path = path;
  std::string queryError;
  if (!parseQuery(query, options, queryError))
    return failure(400, queryError);
  return apiResultHttp(api(store, registry, options));
}

HttpResult staticPage(const std::string& path, const std::string& query, backend::Store& store,
                      analysis::CheckerRegistry& registry) {
  if (path == "/" || path == "/overview") {
    // Overview v0 is a read-only aggregate of the three T-64 list cores.
    auto defectsResult = apiHttp("/api/defects", "", store, registry);
    auto snapshotsResult = apiHttp("/api/snapshots", "", store, registry);
    auto rulesResult = apiHttp("/api/rules", "", store, registry);
    if (defectsResult.httpStatus != 200)
      return defectsResult;
    if (snapshotsResult.httpStatus != 200)
      return snapshotsResult;
    if (rulesResult.httpStatus != 200)
      return rulesResult;
    const std::string combined = "{\"defects\":" + defectsResult.body +
                                 ",\"snapshots\":" + snapshotsResult.body +
                                 ",\"rules\":" + rulesResult.body + "}";
    return htmlPage("KAGAMI Overview", "overview-data", combined);
  }

  if (path == "/defects") {
    auto data = apiHttp("/api/defects", query, store, registry);
    if (data.httpStatus != 200)
      return data;
    return htmlPage("KAGAMI Defects", "defects-data", data.body);
  }

  const std::string detailPrefix = "/defects/";
  if (path.rfind(detailPrefix, 0) == 0 && path.size() > detailPrefix.size()) {
    const std::string id = path.substr(detailPrefix.size());
    auto data = apiHttp("/api/defects", "", store, registry);
    if (data.httpStatus != 200)
      return data;
    const std::string marker = "\"id\":\"" + id + "\"";
    if (data.body.find(marker) == std::string::npos)
      return failure(404, "defect not found: " + id);
    return htmlPage("KAGAMI Defect Detail: " + id, "defect-detail-data", data.body);
  }

  if (path == "/rules") {
    auto data = apiHttp("/api/rules", query, store, registry);
    if (data.httpStatus != 200)
      return data;
    return htmlPage("KAGAMI Rules", "rules-data", data.body);
  }

  if (path == "/snapshots") {
    auto data = apiHttp("/api/snapshots", query, store, registry);
    if (data.httpStatus != 200)
      return data;
    return htmlPage("KAGAMI Snapshots", "snapshots-data", data.body);
  }

  return failure(404, "unknown page: " + path);
}

#ifdef _WIN32
using SocketHandle = SOCKET;
static const SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle = int;
static const SocketHandle kInvalidSocket = -1;
#endif

bool validSocket(SocketHandle socket) {
#ifdef _WIN32
  return socket != INVALID_SOCKET;
#else
  return socket >= 0;
#endif
}

void closeSocket(SocketHandle socket) {
  if (!validSocket(socket))
    return;
#ifdef _WIN32
  closesocket(socket);
#else
  close(socket);
#endif
}

struct WinsockRuntime {
  WinsockRuntime() {
#ifdef _WIN32
    WSADATA data{};
    const int rc = WSAStartup(MAKEWORD(2, 2), &data);
    ready_ = rc == 0;
    if (!ready_)
      error_ = "WSAStartup failed: " + std::to_string(rc);
#else
    ready_ = true;
#endif
  }
  ~WinsockRuntime() {
#ifdef _WIN32
    if (ready_)
      WSACleanup();
#endif
  }
  bool ok() const { return ready_; }
  std::string error() const { return error_; }

 private:
  bool ready_ = false;
  std::string error_;
};

bool sendAll(SocketHandle socket, const std::string& data) {
  size_t offset = 0;
  while (offset < data.size()) {
    const size_t remaining = data.size() - offset;
#ifdef _WIN32
    const int chunk = static_cast<int>(remaining > 0x7fffffff ? 0x7fffffff : remaining);
    const int sent = send(socket, data.data() + offset, chunk, 0);
#else
    // No SIGPIPE when the client has gone away.
    const auto sent = send(socket, data.data() + offset, remaining, MSG_NOSIGNAL);
#endif
    if (sent <= 0)
      return false;
    offset += static_cast<size_t>(sent);
  }
  return true;
}

size_t requestContentLength(const std::string& headers) {
  const std::string key = "Content-Length:";
  size_t position = headers.find(key);
  if (position == std::string::npos)
    return 0;
  position += key.size();
  while (position < headers.size() && (headers[position] == ' ' || headers[position] == '\t'))
    ++position;
  const size_t end = headers.find("\r\n", position);
  std::string value =
      headers.substr(position, end == std::string::npos ? std::string::npos : end - position);
  while (!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r'))
    value.pop_back();
  const size_t first = value.find_first_not_of(" \t");
  if (first != std::string::npos)
    value = value.substr(first);
  size_t length = 0;
  if (!parseSizeValue(value, length))
    return 0;
  return length;
}

std::string readRequest(SocketHandle socket) {
  std::string request;
  char buffer[1024];
  while (request.size() < 65536) {
    const auto received = recv(socket, buffer, sizeof(buffer), 0);
    if (received <= 0)
      break;
    request.append(buffer, static_cast<size_t>(received));
    const size_t headerEnd = request.find("\r\n\r\n");
    if (headerEnd == std::string::npos)
      continue;
    const size_t bodyStart = headerEnd + 4;
    const size_t length = requestContentLength(request.substr(0, headerEnd));
    if (length > 65536 || bodyStart > 65536 - length)
      break; // v0 request cap
    if (request.size() >= bodyStart + length)
      break;
  }
  return request;
}

std::string responseReason(int status) {
  if (status == 200)
    return "OK";
  if (status == 400)
    return "Bad Request";
  if (status == 404)
    return "Not Found";
  return "Internal Server Error";
}

std::string httpResponse(const HttpResult& result) {
  const std::string body = result.body;
  const std::string contentType =
      result.contentType.empty() ? "text/plain; charset=utf-8" : result.contentType;
  return "HTTP/1.1 " + std::to_string(result.httpStatus) + " " + responseReason(result.httpStatus) +
         "\r\nContent-Type: " + contentType + "\r\nContent-Length: " + std::to_string(body.size()) +
         "\r\nConnection: close\r\n\r\n" + body;
}

HttpResult handleConnection(SocketHandle socket, backend::Store& store,
                            analysis::CheckerRegistry& registry, std::string& rawResponse) {
  const std::string request = readRequest(socket);
  const size_t firstSpace = request.find(' ');
  const size_t secondSpace =
      firstSpace == std::string::npos ? std::string::npos : request.find(' ', firstSpace + 1);
  std::string method;
  std::string target;
  if (firstSpace != std::string::npos && secondSpace != std::string::npos) {
    method = request.substr(0, firstSpace);
    target = request.substr(firstSpace + 1, secondSpace - firstSpace - 1);
  }
  const size_t headerEnd = request.find("\r\n\r\n");
  const std::string body =
      headerEnd == std::string::npos ? std::string() : request.substr(headerEnd + 4);
  HttpResult result;
  if (method != "GET" && method != "PATCH")
    result = failure(400, "only GET and PATCH are supported in v0");
  else
    result = handleRequest(method, target, body, store, registry);
  rawResponse = httpResponse(result);
  const bool sent = sendAll(socket, rawResponse);
  closeSocket(socket);
  if (!sent)
    return failure(500, "cannot send HTTP response");
  return result;
}

} // namespace

HttpResult handleGet(const std::string& target, backend::Store& store,
                     analysis::CheckerRegistry& registry) {
  if (target.empty() || target[0] != '/')
    return failure(400, "request target must start with /");
  const size_t queryPosition = target.find('?');
  const std::string path = target.substr(0, queryPosition);
  const std::string query =
      queryPosition == std::string::npos ? std::string() : target.substr(queryPosition + 1);
  if (path.rfind("/api/", 0) == 0)
    return apiHttp(path, query, store, registry);
  return staticPage(path, query, store, registry);
}

HttpResult handleRequest(const std::string& method, const std::string& target,
                         const std::string& body, backend::Store& store,
                         analysis::CheckerRegistry& registry) {
  if (method == "GET")
    return handleGet(target, store, registry);
  if (method != "PATCH")
    return failure(400, "only GET and PATCH are supported in v0");
  if (target.empty() || target[0] != '/')
    return failure(400, "request target must start with /");
  const size_t queryPosition = target.find('?');
  const std::string path = target.substr(0, queryPosition);
  const std::string query =
      queryPosition == std::string::npos ? std::string() : target.substr(queryPosition + 1);
  if (!query.empty())
    return failure(400, "PATCH query is not supported in v0");
  const std::string prefix = "/api/defects/";
  if (path.rfind(prefix, 0) != 0)
    return failure(404, "unknown API path: " + path);

  ApiOptions options;
  options.method = "PATCH";
  options.path = path;
  std::string parseError;
  if (!parsePatchBody(body, options, parseError))
    return failure(400, parseError);
  return apiResultHttp(api(store, registry, options));
}

ServeResult serve(backend::Store& store, analysis::CheckerRegistry& registry,
                  const ServeOptions& options) {
  if (options.port > 65535) {
    ServeResult out;
    out.exitCode = 3;
    out.error = "invalid port";
    return out;
  }
  if (options.once && options.method != "GET" && options.method != "PATCH") {
    ServeResult out;
    out.exitCode = 3;
    out.error = "only GET and PATCH are supported in v0";
    return out;
  }
  if (options.once && (options.requestPath.empty() || options.requestPath[0] != '/')) {
    ServeResult out;
    out.exitCode = 3;
    out.error = "request path must start with /";
    return out;
  }

  WinsockRuntime runtime;
  if (!runtime.ok()) {
    ServeResult out;
    out.exitCode = 2;
    out.error = runtime.error();
    return out;
  }

  SocketHandle listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (!validSocket(listener)) {
    ServeResult out;
    out.exitCode = 2;
    out.error = "cannot create listen socket";
    return out;
  }

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<unsigned short>(options.port));
  address.sin_addr.s_addr = htonl(0x7f000001); // 127.0.0.1
  if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
    closeSocket(listener);
    ServeResult out;
    out.exitCode = 2;
    out.error = "cannot bind listen socket";
    return out;
  }

  unsigned actualPort = options.port;
  if (options.port == 0) {
    sockaddr_in bound{};
#ifdef _WIN32
    int addressLength = sizeof(bound);
#else
    socklen_t addressLength = sizeof(bound);
#endif
    if (getsockname(listener, reinterpret_cast<sockaddr*>(&bound), &addressLength) == 0)
      actualPort = ntohs(bound.sin_port);
  }
  if (listen(listener, 1) != 0) {
    closeSocket(listener);
    ServeResult out;
    out.exitCode = 2;
    out.error = "cannot listen on socket";
    return out;
  }

  ServeResult out;
  out.port = actualPort;
  if (!options.once)
    std::cout << "serving: http://127.0.0.1:" << actualPort << "/\n";
  if (options.openBrowser && !options.once) {
#ifdef _WIN32
    const std::string command =
        "start \"\" \"http://127.0.0.1:" + std::to_string(actualPort) + "/\"";
#else
    const std::string command =
        "xdg-open http://127.0.0.1:" + std::to_string(actualPort) + "/ >/dev/null 2>&1 &";
#endif
    (void)std::system(command.c_str());
  }

  if (options.once) {
    SocketHandle client = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (!validSocket(client)) {
      closeSocket(listener);
      out.exitCode = 2;
      out.error = "cannot create client socket";
      return out;
    }
    sockaddr_in clientAddress{};
    clientAddress.sin_family = AF_INET;
    clientAddress.sin_port = htons(static_cast<unsigned short>(actualPort));
    clientAddress.sin_addr.s_addr = htonl(0x7f000001);
    if (connect(client, reinterpret_cast<sockaddr*>(&clientAddress), sizeof(clientAddress)) != 0) {
      closeSocket(client);
      closeSocket(listener);
      out.exitCode = 2;
      out.error = "cannot connect internal client";
      return out;
    }
    std::string request = options.method + " " + options.requestPath +
                          " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n";
    if (options.method == "PATCH") {
      request += "Content-Type: application/json\r\nContent-Length: " +
                 std::to_string(options.requestBody.size()) + "\r\n";
    }
    request += "\r\n";
    if (options.method == "PATCH")
      request += options.requestBody;
    if (!sendAll(client, request)) {
      closeSocket(client);
      closeSocket(listener);
      out.exitCode = 2;
      out.error = "cannot send internal request";
      return out;
    }

    SocketHandle connection = accept(listener, nullptr, nullptr);
    if (!validSocket(connection)) {
      closeSocket(client);
      closeSocket(listener);
      out.exitCode = 2;
      out.error = "cannot accept internal connection";
      return out;
    }
    std::string rawResponse;
    handleConnection(connection, store, registry, rawResponse);
    closeSocket(listener);

    std::string response;
    char buffer[1024];
    for (;;) {
      const auto received = recv(client, buffer, sizeof(buffer), 0);
      if (received <= 0)
        break;
      response.append(buffer, static_cast<size_t>(received));
    }
    closeSocket(client);
    out.output = std::move(response);
    return out;
  }

  for (;;) {
    SocketHandle connection = accept(listener, nullptr, nullptr);
    if (!validSocket(connection)) {
      out.exitCode = 2;
      out.error = "accept failed";
      break;
    }
    std::string rawResponse;
    handleConnection(connection, store, registry, rawResponse);
  }
  closeSocket(listener);
  return out;
}

} // namespace kagami::dashboard
