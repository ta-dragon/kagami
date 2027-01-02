// src/kagami/engine/external_models.cpp
//
// The table lists functions of libraries that projects link against without
// their source. A function the project defines is analysed, not looked up
// here. Releases of reference-counted objects (X509_free, g_object_unref,
// av_buffer_unref) are not listed: they free only on the last reference, so
// they are left unknown, which also means no leak is reported after them.
// docs/user/models.md lists the table for users.

#include "engine/external_models.h"

#include <charconv>
#include <initializer_list>
#include <set>
#include <vector>

namespace kagami::engine {

namespace {

using Names = std::initializer_list<const char*>;
using Table = std::map<std::string, FunctionModel>;

/// A new block; `size` and `count` are argument indices.
FunctionModel block(Family family, bool nonNull, int size = -1, int count = -1) {
  FunctionModel m;
  m.allocates = family;
  m.neverNull = nonNull;
  m.sizeArg = size;
  m.countArg = count;
  m.keepsArguments = false;
  return m;
}

FunctionModel release(Family family, int arg = 0, bool pointee = false) {
  FunctionModel m;
  m.releases = family;
  m.releasedArg = arg;
  m.releasesPointee = pointee;
  m.keepsArguments = false;
  return m;
}

FunctionModel reallocation(bool nonNull) {
  FunctionModel m;
  m.reallocates = true;
  m.neverNull = nonNull;
  m.keepsArguments = false;
  return m;
}

void add(Table& t, Names names, const FunctionModel& m) {
  for (const char* n : names)
    t[n] = m;
}

Table buildTable() {
  Table t;
  constexpr Family M = Family::Malloc;

  // Wrappers by convention (GNU gnulib, binutils, git and many others): they
  // end the program instead of returning null.
  add(t, {"xmalloc"}, block(M, true, 0));
  add(t, {"xzalloc", "xmalloc_clear"}, block(M, true, 0));
  add(t, {"xcalloc"}, block(M, true, 1, 0));
  add(t, {"xstrdup", "xstrndup", "xmemdup"}, block(M, true));
  add(t, {"xrealloc"}, reallocation(true));
  add(t, {"xfree"}, release(M));

  // GLib.
  add(t, {"g_malloc", "g_malloc0"}, block(M, true, 0));
  add(t, {"g_malloc_n", "g_malloc0_n"}, block(M, true, 1, 0));
  add(t, {"g_try_malloc", "g_try_malloc0"}, block(M, false, 0));
  add(t, {"g_try_malloc_n", "g_try_malloc0_n"}, block(M, false, 1, 0));
  add(t, {"g_strdup",         "g_strndup",           "g_memdup",
          "g_memdup2",        "g_strdup_printf",     "g_strdup_vprintf",
          "g_strconcat",      "g_strjoin",           "g_strjoinv",
          "g_strnfill",       "g_strescape",         "g_strcompress",
          "g_ascii_strdown",  "g_ascii_strup",       "g_utf8_strdown",
          "g_utf8_strup",     "g_path_get_basename", "g_path_get_dirname",
          "g_build_filename", "g_build_path"},
      block(M, true));
  add(t, {"g_realloc", "g_realloc_n"}, reallocation(true));
  add(t, {"g_try_realloc"}, reallocation(false));
  add(t, {"g_free", "g_strfreev", "g_error_free", "g_list_free", "g_slist_free"}, release(M));
  add(t, {"g_clear_error"}, release(M, 0, true));

  // FFmpeg libraries.
  add(t, {"av_malloc", "av_mallocz"}, block(M, false, 0));
  add(t, {"av_calloc", "av_malloc_array", "av_mallocz_array"}, block(M, false, 1, 0));
  add(t, {"av_strdup", "av_strndup", "av_memdup", "av_asprintf"}, block(M, false));
  add(t, {"av_frame_alloc", "av_frame_clone", "av_packet_alloc", "av_packet_clone"},
      block(M, false));
  add(t, {"avcodec_alloc_context3", "avformat_alloc_context", "sws_getContext", "swr_alloc"},
      block(M, false));
  add(t, {"av_realloc", "av_realloc_array"}, reallocation(false));
  add(t, {"av_free", "sws_freeContext", "avformat_free_context"}, release(M));
  add(t,
      {"av_freep", "av_frame_free", "av_packet_free", "avcodec_free_context",
       "avformat_close_input", "av_dict_free", "swr_free"},
      release(M, 0, true));

  // With AV_DICT_DONT_STRDUP_* the dictionary owns the strings passed.
  t["av_dict_set"].takesArguments = true;

  // OpenSSL: what has one owner. Reference-counted objects are only allocated
  // here (see above).
  add(t, {"CRYPTO_malloc", "CRYPTO_zalloc", "OPENSSL_malloc", "OPENSSL_zalloc"},
      block(M, false, 0));
  add(t,
      {"CRYPTO_strdup",
       "CRYPTO_strndup",
       "CRYPTO_memdup",
       "OPENSSL_strdup",
       "BN_new",
       "BN_dup",
       "BN_secure_new",
       "BN_CTX_new",
       "BN_CTX_secure_new",
       "BN_MONT_CTX_new",
       "EVP_MD_CTX_new",
       "EVP_MD_CTX_create",
       "EVP_CIPHER_CTX_new",
       "HMAC_CTX_new",
       "ECDSA_SIG_new",
       "DSA_SIG_new",
       "X509_STORE_CTX_new",
       "OCSP_REQUEST_new",
       "X509_new",
       "X509_REQ_new",
       "X509_CRL_new",
       "X509_STORE_new",
       "EVP_PKEY_new",
       "RSA_new",
       "DH_new",
       "DSA_new",
       "EC_KEY_new",
       "EC_KEY_new_by_curve_name",
       "SSL_new",
       "SSL_CTX_new",
       "BIO_new",
       "BIO_new_file",
       "BIO_new_mem_buf"},
      block(M, false));
  add(t, {"CRYPTO_realloc", "OPENSSL_realloc"}, reallocation(false));
  add(t,
      {"CRYPTO_free", "CRYPTO_clear_free", "OPENSSL_free", "BN_free", "BN_clear_free",
       "BN_CTX_free", "BN_MONT_CTX_free", "EVP_MD_CTX_free", "EVP_MD_CTX_destroy",
       "EVP_CIPHER_CTX_free", "HMAC_CTX_free", "ECDSA_SIG_free", "DSA_SIG_free",
       "X509_STORE_CTX_free", "OCSP_REQUEST_free"},
      release(M));

  // Apache Portable Runtime: a pool owns what is allocated from it.
  for (const char* n : {"apr_palloc", "apr_pcalloc", "apr_pstrdup", "apr_pstrndup", "apr_psprintf",
                        "apr_pstrcat", "apr_pmemdup"})
    t[n].neverNull = true;

  // libxml2, libcurl, SQLite, SDL, Python, Ruby, PHP.
  add(t, {"xmlStrdup", "xmlStrndup", "xmlNewDoc", "xmlNewNode", "xmlBufferCreate"},
      block(M, false));
  add(t, {"xmlFreeDoc", "xmlBufferFree"}, release(M));
  add(t, {"curl_easy_init", "curl_easy_duphandle", "curl_multi_init", "curl_easy_escape"},
      block(M, false));
  add(t, {"curl_easy_cleanup", "curl_multi_cleanup", "curl_slist_free_all", "curl_free"},
      release(M));
  add(t, {"sqlite3_malloc", "sqlite3_malloc64"}, block(M, false, 0));
  add(t, {"sqlite3_mprintf", "sqlite3_vmprintf"}, block(M, false));
  add(t, {"sqlite3_free"}, release(M));
  add(t, {"SDL_malloc"}, block(M, false, 0));
  add(t, {"SDL_calloc"}, block(M, false, 1, 0));
  add(t, {"SDL_strdup"}, block(M, false));
  add(t, {"SDL_free"}, release(M));
  add(t, {"PyMem_Malloc", "PyMem_RawMalloc"}, block(M, false, 0));
  add(t, {"PyMem_Free", "PyMem_RawFree"}, release(M));
  add(t, {"ruby_xmalloc"}, block(M, true, 0));
  add(t, {"ruby_xcalloc", "ruby_xmalloc2"}, block(M, true, 1, 0));
  add(t, {"ruby_xfree"}, release(M));
  add(t, {"emalloc", "pemalloc"}, block(M, true, 0));
  add(t, {"estrdup", "estrndup", "pestrdup"}, block(M, true));
  add(t, {"efree", "pefree"}, release(M));

  // X11 and POSIX.
  add(t, {"XOpenDisplay", "XCreateGC"}, block(M, false));
  add(t, {"XCloseDisplay", "XFree"}, release(M));
  add(t, {"XFreeGC"}, release(M, 1));
  add(t, {"__sched_cpualloc"}, block(M, false));
  add(t, {"__sched_cpufree"}, release(M));

  // Linux kernel.
  add(t, {"kmalloc", "kzalloc", "vmalloc", "vzalloc", "kvmalloc", "kvzalloc"}, block(M, false, 0));
  add(t, {"kcalloc", "kmalloc_array"}, block(M, false, 1, 0));
  add(t, {"kstrdup", "kstrndup", "kmemdup", "kasprintf"}, block(M, false));
  add(t, {"kfree", "vfree", "kvfree", "kzfree", "kfree_sensitive"}, release(M));

  // POSIX and C: null when there is no such entry, or on failure.
  for (const char* n : {"crypt",
                        "dlopen",
                        "dlsym",
                        "freopen",
                        "getcwd",
                        "getgrent",
                        "getgrgid",
                        "getgrnam",
                        "gethostbyaddr",
                        "gethostbyname",
                        "getlogin",
                        "getprotobyname",
                        "getprotobynumber",
                        "getpwent",
                        "getpwnam",
                        "getpwuid",
                        "getservbyname",
                        "getservbyport",
                        "gmtime_r",
                        "inet_ntop",
                        "lfind",
                        "localtime_r",
                        "ptsname",
                        "realpath",
                        "strptime",
                        "tempnam",
                        "tfind",
                        "ttyname"})
    t[n].mayReturnNull = true;

  // Never return.
  for (const char* n : {"__assert",
                        "__assert_rtn",
                        "__assert_perror_fail",
                        "g_assertion_message",
                        "g_assertion_message_expr",
                        "g_assertion_message_cmpnum",
                        "g_assertion_message_cmpstr",
                        "pthread_exit",
                        "thrd_exit",
                        "siglongjmp",
                        "_longjmp",
                        "ExitProcess",
                        "ExitThread",
                        "__fortify_fail",
                        "lua_error",
                        "luaL_error",
                        "rb_raise",
                        "rb_memerror",
                        "png_error",
                        "__builtin_trap",
                        "__builtin_unreachable"})
    t[n].noReturn = true;
  return t;
}

const Table& table() {
  static const Table t = buildTable();
  return t;
}

/// `P_malloc`, `PAlloc`, ... for a release `P_free` or `PFree`: the names of
/// the allocators it would be the release of. Empty for any other name.
std::set<std::string> partnersOf(const std::string& name) {
  std::set<std::string> out;
  if (name.size() < 4)
    return out;
  const std::string prefix = name.substr(0, name.size() - 4);
  const std::string end = name.substr(name.size() - 4);
  if (end != "free" && end != "Free" && end != "FREE")
    return out;
  for (const char* word : {"alloc", "calloc", "malloc", "mallocz", "realloc", "strdup", "zalloc",
                           "Alloc", "Calloc", "Malloc", "Realloc", "Strdup", "ALLOC", "MALLOC"})
    out.insert(prefix + word);
  return out;
}

/// A function of one of these names that returns a pointer is declared.
bool declaresOne(const ir::Node& n, const std::set<std::string>& names) {
  if (n.kind == ir::Node::Kind::Function)
    return names.count(n.name) && n.type && n.type->returnType &&
           n.type->returnType->canonicalKind == ir::Type::Kind::Pointer;
  for (const ir::Node* k : n.kids) {
    if (k && declaresOne(*k, names))
      return true;
  }
  return false;
}

const ir::Node* functionNamed(const ir::Node& n, const std::string& name) {
  if (n.kind == ir::Node::Kind::Function)
    return n.name == name ? &n : nullptr;
  for (const ir::Node* k : n.kids) {
    if (const ir::Node* found = k ? functionNamed(*k, name) : nullptr)
      return found;
  }
  return nullptr;
}

bool isInteger(const ir::Type* t) {
  if (!t)
    return false;
  using Kind = ir::Type::Kind;
  switch (t->canonicalKind) {
  case Kind::Char:
  case Kind::SChar:
  case Kind::UChar:
  case Kind::Short:
  case Kind::UShort:
  case Kind::Int:
  case Kind::UInt:
  case Kind::Long:
  case Kind::ULong:
  case Kind::LongLong:
  case Kind::ULongLong:
  case Kind::Enum:
    return true;
  default:
    return false;
  }
}

bool isVoidPointer(const ir::Type* t) {
  return t && t->canonicalKind == ir::Type::Kind::Pointer && t->pointee &&
         t->pointee->canonicalKind == ir::Type::Kind::Void;
}

std::vector<std::string_view> words(std::string_view line) {
  std::vector<std::string_view> out;
  size_t at = 0;
  while (at < line.size()) {
    const size_t start = line.find_first_not_of(" \t\r", at);
    if (start == std::string_view::npos || line[start] == '#')
      break;
    size_t end = line.find_first_of(" \t\r", start);
    if (end == std::string_view::npos)
      end = line.size();
    out.push_back(line.substr(start, end - start));
    at = end;
  }
  return out;
}

bool familyOf(std::string_view word, Family& out) {
  static const std::pair<std::string_view, Family> kFamilies[] = {
      {"malloc", Family::Malloc},      {"new", Family::New},   {"newarray", Family::NewArray},
      {"file", Family::File},          {"pipe", Family::Pipe}, {"descriptor", Family::Descriptor},
      {"directory", Family::Directory}};
  for (const auto& [name, family] : kFamilies) {
    if (name == word) {
      out = family;
      return true;
    }
  }
  return false;
}

/// `key=N` with N from 1: the argument index from 0.
bool index(std::string_view word, std::string_view key, int& out) {
  if (word.size() <= key.size() || word.substr(0, key.size()) != key || word[key.size()] != '=')
    return false;
  int n = 0;
  const char* end = word.data() + word.size();
  const auto parsed = std::from_chars(word.data() + key.size() + 1, end, n);
  if (parsed.ec != std::errc() || parsed.ptr != end || n < 1)
    return false;
  out = n - 1;
  return true;
}

} // namespace

std::string parseModels(std::string_view text, UserModels& out) {
  size_t line = 0;
  for (size_t at = 0; at <= text.size();) {
    size_t end = text.find('\n', at);
    if (end == std::string_view::npos)
      end = text.size();
    const std::vector<std::string_view> w = words(text.substr(at, end - at));
    at = end + 1;
    ++line;
    if (w.empty())
      continue;
    const auto wrong = [&](const std::string& what) {
      return "line " + std::to_string(line) + ": " + what;
    };
    if (w.size() < 2)
      return wrong("a name is missing");
    const std::string_view kind = w[0];
    FunctionModel m;
    Family family = Family::Malloc;
    bool nonNull = false;
    int arg = 0, size = -1, count = -1;
    for (size_t i = 2; i < w.size(); ++i) {
      const bool allocation = kind == "alloc", release = kind == "free" || kind == "freep";
      if ((allocation || release) && familyOf(w[i], family))
        continue;
      if ((allocation || kind == "realloc") && w[i] == "nonnull") {
        nonNull = true;
        continue;
      }
      if (release && index(w[i], "arg", arg))
        continue;
      if (allocation && (index(w[i], "size", size) || index(w[i], "count", count)))
        continue;
      return wrong("unknown word '" + std::string(w[i]) + "'");
    }
    if (kind == "alloc") {
      m = block(family, nonNull, size, count);
    } else if (kind == "realloc") {
      m = reallocation(nonNull);
    } else if (kind == "free" || kind == "freep") {
      m = release(family, arg, kind == "freep");
    } else if (kind == "noreturn") {
      m.noReturn = true;
    } else if (kind == "takes") {
      m.takesArguments = true;
    } else if (kind == "nonnull") {
      m.neverNull = true;
    } else if (kind == "nullable") {
      m.mayReturnNull = true;
    } else if (kind != "keep") {
      return wrong("unknown kind '" + std::string(kind) + "'");
    }
    out.functions[std::string(w[1])] = m;
  }
  return {};
}

const FunctionModel* releaseByDeclaration(const std::string& name, const ir::Type* type,
                                          const ir::TranslationUnit& unit) {
  static const FunctionModel model = [] {
    FunctionModel m = release(Family::Malloc);
    m.releasesByName = true;
    return m;
  }();
  if (!type || !type->returnType || type->returnType->canonicalKind != ir::Type::Kind::Void ||
      type->paramTypes.empty() || !isVoidPointer(type->paramTypes[0]))
    return nullptr;
  // One that records the caller takes `(pointer, file, line)`.
  if (type->paramTypes.size() != 1 && type->paramTypes.size() != 3)
    return nullptr;
  const std::set<std::string> partners = partnersOf(name);
  if (partners.empty() || !unit.root || !declaresOne(*unit.root, partners))
    return nullptr;
  if (type->paramTypes.size() == 1)
    return &model;
  const ir::Type* file = type->paramTypes[1];
  const ir::Type* line = type->paramTypes[2];
  const bool where =
      file && file->canonicalKind == ir::Type::Kind::Pointer && file->pointee &&
      (file->pointee->canonicalKind == ir::Type::Kind::SChar ||
       file->pointee->canonicalKind == ir::Type::Kind::Char) &&
      line &&
      (line->canonicalKind == ir::Type::Kind::Int || line->canonicalKind == ir::Type::Kind::UInt);
  return where ? &model : nullptr;
}

const FunctionModel* allocatorByDeclaration(const std::string& name, const ir::Type* type,
                                            const ir::TranslationUnit& unit, bool nonNull) {
  enum Shape { Bytes, Counted, Resize, Copy };
  // Longest first: `P_calloc` is not `P_c` + `alloc`.
  static const struct {
    std::string_view end, release;
    Shape shape;
  } kEnds[] = {
      {"realloc", "free", Resize}, {"mallocz", "free", Bytes},  {"strndup", "free", Copy},
      {"calloc", "free", Counted}, {"malloc", "free", Bytes},   {"zalloc", "free", Bytes},
      {"strdup", "free", Copy},    {"alloc", "free", Bytes},    {"Realloc", "Free", Resize},
      {"Calloc", "Free", Counted}, {"Malloc", "Free", Bytes},   {"Strdup", "Free", Copy},
      {"Alloc", "Free", Bytes},    {"REALLOC", "FREE", Resize}, {"CALLOC", "FREE", Counted},
      {"MALLOC", "FREE", Bytes},   {"STRDUP", "FREE", Copy},    {"ALLOC", "FREE", Bytes}};
  if (!type || !type->returnType || type->returnType->canonicalKind != ir::Type::Kind::Pointer ||
      !unit.root)
    return nullptr;
  for (const auto& [end, freed, shape] : kEnds) {
    if (name.size() <= end.size() || std::string_view(name).substr(name.size() - end.size()) != end)
      continue;
    const std::string release = name.substr(0, name.size() - end.size()) + std::string(freed);
    const ir::Node* counterpart = functionNamed(*unit.root, release);
    if (!counterpart || !releaseByDeclaration(release, counterpart->type, unit))
      return nullptr;
    const auto& p = type->paramTypes;
    // `(size)`, or one that records the caller: `(size, file, line)`.
    const size_t extra = shape == Copy                                      ? 0
                         : p.size() >= 3 && p.back() && isInteger(p.back()) ? 2
                                                                            : 0;
    const size_t n = p.size() - std::min(extra, p.size());
    bool fits = false;
    switch (shape) {
    case Bytes:
      fits = n == 1 && isInteger(p[0]) && isVoidPointer(type->returnType);
      break;
    case Counted:
      fits = n == 2 && isInteger(p[0]) && isInteger(p[1]) && isVoidPointer(type->returnType);
      break;
    case Resize:
      fits = n == 2 && p[0] && p[0]->canonicalKind == ir::Type::Kind::Pointer && isInteger(p[1]) &&
             isVoidPointer(type->returnType);
      break;
    case Copy:
      fits = !p.empty() && p.size() <= 2 && p[0] && p[0]->canonicalKind == ir::Type::Kind::Pointer;
      break;
    }
    if (!fits)
      return nullptr;
    static const std::vector<FunctionModel> models = [] {
      std::vector<FunctionModel> out;
      for (const bool never : {false, true}) {
        out.push_back(block(Family::Malloc, never, 0));
        out.push_back(block(Family::Malloc, never, 1, 0));
        out.push_back(reallocation(never));
        out.push_back(block(Family::Malloc, never));
      }
      return out;
    }();
    return &models[(nonNull ? 4 : 0) + shape];
  }
  return nullptr;
}

const FunctionModel* findExternalModel(const std::string& name, const UserModels* user) {
  if (user) {
    if (const auto it = user->functions.find(name); it != user->functions.end())
      return &it->second;
  }
  const auto it = table().find(name);
  return it == table().end() ? nullptr : &it->second;
}

} // namespace kagami::engine
