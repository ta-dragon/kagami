// src/kagami/checkers/api_crypto.cpp — weak cryptography (327, 328, 326, 780,
// 325, 338) and secrets written into the program or handled in the clear
// (259, 321, 798, 319, 256).
//
// Algorithms are known by the function or constant that selects them. A secret
// is known by where it goes: an argument that takes a password or a key. Only
// the last rule of the secrets looks at the name of a variable.

#include "checkers/api_checkers.h"
#include "checkers/ast_checker.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace kagami::checkers {

namespace {

using namespace ast;
using analysis::Impact;

// --- weak algorithms -------------------------------------------------------

std::string lower(std::string s) {
  for (char& c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

/// The broken cipher a function name selects, or "".
std::string brokenCipher(const std::string& name) {
  for (const auto& [prefix, what] :
       {std::pair{"EVP_des_ede", "triple DES"}, std::pair{"EVP_des", "DES"},
        std::pair{"EVP_desx", "DES"}, std::pair{"EVP_rc2", "RC2"}, std::pair{"EVP_rc4", "RC4"},
        std::pair{"DES_ede3_", "triple DES"}, std::pair{"DES_ede2_", "triple DES"},
        std::pair{"DES_ecb", "DES"}, std::pair{"DES_ncbc", "DES"}, std::pair{"DES_cbc", "DES"},
        std::pair{"DES_cfb", "DES"}, std::pair{"DES_set_key", "DES"},
        std::pair{"RC4_set_key", "RC4"}, std::pair{"RC2_set_key", "RC2"},
        std::pair{"mbedtls_des3_", "triple DES"}, std::pair{"mbedtls_des_", "DES"},
        std::pair{"mbedtls_arc4_", "RC4"}}) {
    if (startsWith(name, prefix))
      return what;
  }
  return name == "RC4" ? "RC4" : "";
}

std::string weakDigest(const std::string& name) {
  for (const auto& [prefix, what] :
       {std::pair{"MD2", "MD2"}, std::pair{"MD4", "MD4"}, std::pair{"MD5", "MD5"},
        std::pair{"SHA1", "SHA-1"}, std::pair{"mbedtls_md5", "MD5"},
        std::pair{"mbedtls_sha1", "SHA-1"}, std::pair{"EVP_md2", "MD2"},
        std::pair{"EVP_md4", "MD4"}, std::pair{"EVP_md5", "MD5"}, std::pair{"EVP_sha1", "SHA-1"}}) {
    const std::string p = prefix;
    if (name == p || startsWith(name, (p + "_Init").c_str()) ||
        startsWith(name, (p + "_ret").c_str()) ||
        (p.rfind("mbedtls", 0) == 0 && startsWith(name, (p + "_starts").c_str())))
      return what;
  }
  return "";
}

/// CryptoAPI ALG_ID values (wincrypt.h).
std::string weakAlgId(long long id) {
  switch (id) {
  case 0x6601:
    return "DES";
  case 0x6603:
  case 0x6609:
    return "triple DES";
  case 0x6604:
    return "DESX";
  case 0x6602:
    return "RC2";
  case 0x6801:
    return "RC4";
  case 0x8001:
    return "MD2";
  case 0x8002:
    return "MD4";
  case 0x8003:
    return "MD5";
  case 0x8004:
    return "SHA-1";
  default:
    return "";
  }
}

bool isRsaAlgId(long long id) { return id == 0xa400 || id == 0x2400 || id == 1 || id == 2; }

/// A digest selector given to a signing or password-derivation function.
bool signsOrDerives(const std::string& name) {
  return startsWith(name, "EVP_Sign") || startsWith(name, "EVP_Verify") ||
         startsWith(name, "EVP_DigestSign") || startsWith(name, "EVP_DigestVerify") ||
         name == "PKCS5_PBKDF2_HMAC" || name == "EVP_BytesToKey";
}

void weakCrypto(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  const auto report = [&](const Node& at, int cwe, int integrity, Impact impact,
                          const std::string& message) {
    sink.report(f, at, {{cwe}, integrity, impact, message});
  };
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    if (name.empty())
      continue;
    if (const std::string cipher = brokenCipher(name); !cipher.empty()) {
      report(*call, 327, 4, Impact::Medium, cipher + " ('" + name + "') is broken; use AES");
      continue;
    }
    if (startsWith(name, "EVP_") && name.size() > 4 &&
        name.compare(name.size() - 4, 4, "_ecb") == 0) {
      report(*call, 327, 3, Impact::Medium,
             "ECB mode ('" + name + "') shows which blocks of the plaintext are equal");
      continue;
    }
    if (const std::string digest = weakDigest(name); !digest.empty()) {
      // A digest of its own may be a plain checksum.
      const Node* child = nullptr;
      const Node* up = f.context(call, &child);
      const bool signing = up && up->kind == Kind::Call && signsOrDerives(calleeName(*up));
      const bool old = digest == "MD2" || digest == "MD4";
      report(*call, 328, signing ? 4 : 2, signing || old ? Impact::Medium : Impact::Low,
             signing ? digest + " is not collision resistant: not for signatures or passwords"
                     : digest + " ('" + name +
                           "') is not collision resistant; fine only as a "
                           "checksum");
      continue;
    }
    if (name == "CryptDeriveKey" || name == "CryptGenKey" || name == "CryptCreateHash") {
      const auto id = constant(unit, arg(*call, 1));
      if (!id)
        continue;
      if (const std::string what = weakAlgId(*id); !what.empty()) {
        const bool digest = *id >= 0x8000;
        report(*call, digest ? 328 : 327, 4, digest ? Impact::Low : Impact::Medium,
               what + " is selected in '" + name + "'; " + (digest ? "use SHA-256" : "use AES"));
        continue;
      }
      if (name == "CryptGenKey" && isRsaAlgId(*id)) {
        const auto flags = constant(unit, arg(*call, 2));
        const long long bits = flags ? (*flags >> 16) & 0xffff : 0;
        if (bits > 0 && bits < 2048)
          report(*call, 326, 4, Impact::Medium,
                 "RSA key of " + std::to_string(bits) + " bits; use at least 2048");
      }
      continue;
    }
    size_t bitsAt = SIZE_MAX;
    if (name == "RSA_generate_key")
      bitsAt = 0;
    else if (name == "RSA_generate_key_ex" || name == "EVP_PKEY_CTX_set_rsa_keygen_bits" ||
             name == "DH_generate_parameters_ex" ||
             name == "EVP_PKEY_CTX_set_dh_paramgen_prime_len")
      bitsAt = 1;
    else if (name == "DH_generate_parameters" || name == "EVP_RSA_gen")
      bitsAt = 0;
    else if (name == "mbedtls_rsa_gen_key")
      bitsAt = 3;
    if (bitsAt != SIZE_MAX) {
      const auto bits = constant(unit, arg(*call, bitsAt));
      if (bits && *bits > 0 && *bits < 2048)
        report(*call, 326, 4, Impact::Medium,
               std::to_string(*bits) + "-bit key in '" + name + "'; use at least 2048");
      continue;
    }
    // RSA_NO_PADDING is 3.
    // RSA_PKCS1_PADDING is 1; signatures may use it, encryption should not.
    const bool encrypts = std::any_of(f.calls.begin(), f.calls.end(), [](const Node* c) {
      return isCallTo(c, {"EVP_PKEY_encrypt_init", "EVP_PKEY_decrypt_init",
                          "EVP_PKEY_encrypt_init_ex", "EVP_PKEY_decrypt_init_ex"});
    });
    if ((name == "RSA_public_encrypt" && argCount(*call) == 5 &&
         constant(unit, arg(*call, 4)) == 1) ||
        (name == "EVP_PKEY_CTX_set_rsa_padding" && encrypts &&
         constant(unit, arg(*call, 1)) == 1)) {
      report(*call, 780, 4, Impact::Medium,
             "PKCS#1 v1.5 padding for encryption allows padding oracles; use OAEP");
    } else if ((name == "RSA_public_encrypt" || name == "RSA_private_encrypt") &&
               argCount(*call) == 5 && constant(unit, arg(*call, 4)) == 3) {
      report(*call, 780, 4, Impact::Medium, "RSA without padding; use OAEP");
    } else if (name == "EVP_PKEY_CTX_set_rsa_padding" && constant(unit, arg(*call, 1)) == 3) {
      report(*call, 780, 4, Impact::Medium, "RSA without padding; use OAEP");
    } else if (name == "BCryptOpenAlgorithmProvider") {
      const auto text = literalText(arg(*call, 1));
      const std::string what = text ? lower(*text) : "";
      if (what == "des" || what == "3des" || what == "rc2" || what == "rc4" || what == "desx")
        report(*call, 327, 4, Impact::Medium, *text + " is broken; use AES");
    }
  }
}

// --- a missing step of the CryptoAPI key derivation ------------------------

void missingStep(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  std::set<int> created, fed, handedOn;
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    for (size_t i = 0; i < argCount(*call); ++i) {
      const Node* a = stripCasts(arg(*call, i));
      if (a && a->kind == Kind::Unary && a->opSpelling == "&" && !a->kids.empty() &&
          name == "CryptCreateHash")
        created.insert(referencedDecl(a->kids[0]));
      const int id = a && a->kind == Kind::DeclRef ? a->declId : -1;
      if (id < 0)
        continue;
      if (name == "CryptHashData" && i == 0)
        fed.insert(id);
      else if (name != "CryptDeriveKey" && name != "CryptDestroyHash")
        handedOn.insert(id);
    }
  }
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    const size_t at = name == "CryptDeriveKey" ? 2 : name == "CryptHashData" ? 0 : SIZE_MAX;
    if (at == SIZE_MAX)
      continue;
    const Node* handle = stripCasts(arg(*call, at));
    if (!handle || handle->kind != Kind::DeclRef)
      continue;
    const auto decl = unit.decls.find(handle->declId);
    // Only a handle of this function: others may be prepared elsewhere.
    if (decl == unit.decls.end() || decl->second->kind != Kind::Var ||
        decl->second->hasStaticStorage)
      continue;
    bool local = false;
    for (const Node* n : f.nodes)
      local = local || n == decl->second;
    if (!local || handedOn.count(handle->declId))
      continue;
    const auto writes = unit.writes.find(handle->declId);
    bool assigned = false; // by something other than 0
    if (writes != unit.writes.end()) {
      for (const Node* value : writes->second) {
        const auto v = value ? constant(unit, value) : std::nullopt;
        const bool address = !value; // &h, counted through `created`
        assigned = assigned || (!address && !(v && *v == 0));
      }
    }
    if (assigned)
      continue;
    if (!created.count(handle->declId))
      sink.report(f, *call,
                  {{325},
                   4,
                   Impact::Medium,
                   "the hash '" + handle->name + "' is used but CryptCreateHash never made it"});
    else if (name == "CryptDeriveKey" && !fed.count(handle->declId))
      sink.report(f, *call,
                  {{325},
                   4,
                   Impact::Medium,
                   "a key is derived from the hash '" + handle->name +
                       "' before any data was hashed: it is the same for everybody"});
  }
}

// --- weak random numbers ---------------------------------------------------

bool isWeakRandom(const Node* n) {
  return isCallTo(n, {"rand", "rand_r", "random", "lrand48", "mrand48", "drand48"});
}

/// Arguments that take a key, an IV or a salt: name → positions.
const std::map<std::string, std::vector<size_t>>& keyArguments() {
  static const std::map<std::string, std::vector<size_t>> table = {
      {"EVP_EncryptInit_ex", {3, 4}},
      {"EVP_DecryptInit_ex", {3, 4}},
      {"EVP_CipherInit_ex", {3, 4}},
      {"EVP_EncryptInit", {2, 3}},
      {"EVP_DecryptInit", {2, 3}},
      {"EVP_CipherInit", {2, 3}},
      {"AES_set_encrypt_key", {0}},
      {"AES_set_decrypt_key", {0}},
      {"DES_set_key", {0}},
      {"RC4_set_key", {2}},
      {"BF_set_key", {2}},
      {"HMAC", {1}},
      {"HMAC_Init_ex", {1}},
      {"HMAC_Init", {1}},
      {"mbedtls_aes_setkey_enc", {1}},
      {"mbedtls_aes_setkey_dec", {1}},
      {"PKCS5_PBKDF2_HMAC", {2}},
      {"crypt", {1}},
      {"crypto_secretbox_easy", {3, 4}},
      {"crypto_secretbox_open_easy", {4}}};
  return table;
}

/// The variable a buffer argument names: `buf`, `&buf[0]`, `buf + 4`.
int bufferDecl(const Node* n) {
  n = stripCasts(n);
  if (!n)
    return -1;
  if (n->kind == Kind::DeclRef)
    return n->declId;
  if (n->kind == Kind::Unary && n->opSpelling == "&" && !n->kids.empty())
    return bufferDecl(n->kids[0]);
  if (n->kind == Kind::ArraySubscript && !n->kids.empty())
    return bufferDecl(n->kids[0]);
  if (n->kind == Kind::Binary && (n->opSpelling == "+" || n->opSpelling == "-") &&
      n->kids.size() == 2)
    return bufferDecl(n->kids[0]);
  return -1;
}

void weakRandom(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  // Buffers filled element by element from rand().
  std::map<int, const Node*> random;
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Binary || n->opSpelling != "=" || n->kids.size() != 2 ||
        !anyOf(n->kids[1], [](const Node& k) { return isWeakRandom(&k); }))
      continue;
    const Node* lhs = strip(n->kids[0]);
    if (lhs && lhs->kind == Kind::ArraySubscript)
      random.emplace(bufferDecl(lhs), n);
  }
  for (const Node* call : f.calls) {
    const auto it = keyArguments().find(calleeName(*call));
    if (it == keyArguments().end())
      continue;
    for (const size_t i : it->second) {
      const Node* a = arg(*call, i);
      if (!a)
        continue;
      const Node* source = nullptr;
      if (anyOf(a, [](const Node& k) { return isWeakRandom(&k); }))
        source = call;
      else if (const auto r = random.find(bufferDecl(a)); r != random.end() && r->first >= 0)
        source = r->second;
      if (source)
        sink.report(f, *source,
                    {{338},
                     4,
                     Impact::High,
                     "a key, IV or salt for '" + it->first +
                         "' comes from a predictable generator; use the system's random source"});
    }
  }
}

// --- what a buffer holds ---------------------------------------------------

/// How the content of a buffer of this function comes to be.
struct Content {
  bool literal = false;    ///< a string or constant list was put into it
  bool other = false;      ///< something that is not a constant may be in it
  bool fromSocket = false; ///< recv()
  bool fromFile = false;   ///< read from a file that is not the terminal
  const Node* origin = nullptr;
};

/// `data = buffer;` makes `data` another name of `buffer`.
int target(const UnitFacts& unit, int id, int depth = 0) {
  const auto writes = unit.writes.find(id);
  if (id < 0 || writes == unit.writes.end() || depth > 4)
    return id;
  int to = -1;
  for (const Node* value : writes->second) {
    const Node* v = value ? stripCasts(value) : nullptr;
    if (!v)
      return id;
    if (literalText(v) && literalText(v)->empty())
      continue; // `data = "";` before the buffer is chosen
    if (constant(unit, v) == 0)
      continue;
    const int other = v->kind == Kind::DeclRef && typeOf(v) && isArray(typeOf(v)) ? v->declId : -1;
    if (other < 0 || (to >= 0 && to != other))
      return id;
    to = other;
  }
  return to >= 0 ? to : id;
}

/// Functions that only read the buffer they are given.
bool onlyReads(const std::string& name, size_t argument) {
  static const std::set<std::string> readers = {
      "strlen", "wcslen",  "strcmp", "wcscmp",    "strncmp",   "wcsncmp",
      "printf", "wprintf", "puts",   "fprintf",   "fwprintf",  "strchr",
      "wcschr", "strcspn", "memcmp", "printLine", "printWLine"};
  if (readers.count(name))
    return true;
  return (name == "strcpy" || name == "wcscpy" || name == "strncpy" || name == "memcpy" ||
          name == "strcat" || name == "wcscat") &&
         argument > 0;
}

/// The function of this unit that a call names, when it has a body.
const Node* definition(const UnitFacts& unit, const Node& call) {
  if (calleeName(call).empty())
    return nullptr;
  const auto it = unit.decls.find(referencedDecl(call.kids.front()));
  if (it == unit.decls.end() || it->second->kind != Kind::Function || it->second->kids.empty() ||
      it->second->kids.back()->kind != Kind::Compound)
    return nullptr;
  return it->second;
}

/// The parameter is a pointer to const: the callee does not write the buffer.
bool takesConst(const Node& call, size_t argument) {
  const Node* callee = call.kids.empty() ? nullptr : strip(call.kids.front());
  const ir::Type* t = callee ? canonical(callee->type) : nullptr;
  if (t && t->kind == ir::Type::Kind::Pointer)
    t = canonical(t->pointee);
  if (!t || argument >= t->paramTypes.size())
    return false;
  const ir::Type* item = pointee(t->paramTypes[argument]);
  return item && item->spelling.rfind("const ", 0) == 0;
}

/// The argument that receives data for the functions that read.
size_t receivingArgument(const std::string& name) {
  if (name == "recv" || name == "recvfrom" || name == "read" || name == "ReadFile")
    return 1;
  if (name == "fgets" || name == "fgetws" || name == "fread" || name == "gets")
    return 0;
  return SIZE_MAX;
}

bool isStdin(const Node* n) {
  n = stripCasts(n);
  return anyOf(n, [](const Node& k) {
    return (k.kind == Kind::DeclRef &&
            (k.name == "stdin" || k.name == "__acrt_iob_func" || k.name == "__iob_func")) ||
           (k.kind == Kind::DeclRef && k.name == "__stdinp");
  });
}

bool isConstantList(const UnitFacts& unit, const Node& init) {
  if (init.kind != Kind::InitList || init.kids.empty())
    return false;
  bool nonZero = false;
  for (const Node* k : init.kids) {
    const auto v = constant(unit, k);
    if (!v)
      return false;
    nonZero = nonZero || *v != 0;
  }
  return nonZero;
}

/// The content of the variable `id` as far as this function writes it. `id` is
/// already resolved through `target`.
Content content(const UnitFacts& unit, const FunctionFacts& f, int id) {
  Content c;
  const auto decl = unit.decls.find(id);
  if (id < 0 || decl == unit.decls.end() || decl->second->kind != Kind::Var) {
    c.other = true;
    return c;
  }
  const ir::Type* type = canonical(decl->second->type);
  const bool array = isArray(type);
  const auto value = [&](const Node* v) {
    if (!v) {
      c.other = true;
      return;
    }
    const Node* s = stripCasts(v);
    if (const auto text = literalText(s)) {
      if (!text->empty()) {
        c.literal = true;
        c.origin = s;
      }
    } else if (s && s->kind == Kind::InitList) {
      if (isConstantList(unit, *s)) {
        c.literal = true;
        c.origin = s;
      } else if (anyOf(s, [&](const Node& k) {
                   return k.kind != Kind::InitList && !constant(unit, &k) && k.kids.empty();
                 })) {
        c.other = true;
      }
    } else if (!(s && constant(unit, s) == 0) &&
               !(s && s->kind == Kind::DeclRef && isArray(typeOf(s)) && !array)) {
      c.other = true;
    }
  };
  if (const auto writes = unit.writes.find(id); writes != unit.writes.end()) {
    for (const Node* v : writes->second)
      value(v);
  }
  // Stores into elements and calls that take the buffer, through any name of it.
  for (const Node* n : f.nodes) {
    if (n->kind == Kind::Binary && n->kids.size() == 2 && n->opSpelling == "=") {
      const Node* lhs = strip(n->kids[0]);
      if (lhs && lhs->kind == Kind::ArraySubscript && target(unit, bufferDecl(lhs)) == id) {
        const auto v = constant(unit, n->kids[1]);
        if (!v)
          c.other = true;
      }
    }
    if (n->kind != Kind::Call)
      continue;
    const std::string name = calleeName(*n);
    for (size_t i = 0; i < argCount(*n); ++i) {
      if (target(unit, bufferDecl(arg(*n, i))) != id)
        continue;
      if ((name == "strcpy" || name == "wcscpy" || name == "strncpy" || name == "wcsncpy" ||
           name == "strcat" || name == "wcscat" || name == "memcpy" || name == "memmove" ||
           name == "strcpy_s" || name == "wcscpy_s" || name == "strdup") &&
          i == 0) {
        const Node* from = arg(*n, name.find("_s") != std::string::npos ? 2 : 1);
        if (const auto text = literalText(stripCasts(from)); text && !text->empty()) {
          c.literal = true;
          c.origin = n;
        } else if (!text) {
          c.other = true;
        }
      } else if (i == receivingArgument(name)) {
        const bool terminal = (name == "fgets" || name == "fgetws" || name == "fread") &&
                              isStdin(arg(*n, argCount(*n) - 1));
        if (name == "recv" || name == "recvfrom") {
          c.fromSocket = true;
          c.origin = n;
        } else if (!terminal && name != "read" && name != "gets") {
          c.fromFile = true;
          c.origin = n;
        }
        c.other = true;
      } else if (!onlyReads(name, i) && !takesConst(*n, i) && receivingArgument(name) == SIZE_MAX &&
                 keyArguments().count(name) == 0 && name != "LogonUserA" && name != "LogonUserW" &&
                 name != "CryptHashData" && name != "mysql_real_connect") {
        c.other = true; // somebody else may write or transform it
      }
    }
  }
  return c;
}

// --- where secrets go ------------------------------------------------------

enum class Secret { Password, Key };

struct Use {
  size_t at;
  Secret kind;
};

std::vector<Use> secretArguments(const UnitFacts& unit, const Node& call) {
  const std::string name = calleeName(call);
  static const std::map<std::string, size_t> passwords = {{"mysql_real_connect", 3},
                                                          {"mysql_connect", 3},
                                                          {"mysql_change_user", 2},
                                                          {"LogonUserA", 2},
                                                          {"LogonUserW", 2},
                                                          {"LogonUserExA", 2},
                                                          {"LogonUserExW", 2},
                                                          {"CreateProcessWithLogonW", 2},
                                                          {"SQLConnect", 5},
                                                          {"SQLConnectA", 5},
                                                          {"SQLConnectW", 5},
                                                          {"ldap_simple_bind", 2},
                                                          {"ldap_simple_bind_s", 2},
                                                          {"ldap_bind_s", 2},
                                                          {"WNetAddConnection2A", 1},
                                                          {"WNetAddConnection2W", 1},
                                                          {"libssh2_userauth_password", 2}};
  if (const auto it = passwords.find(name); it != passwords.end())
    return {{it->second, Secret::Password}};
  if (name == "crypt")
    return {{0, Secret::Password}};
  if (name == "PKCS5_PBKDF2_HMAC")
    return {{0, Secret::Password}};
  if (name == "curl_easy_setopt" && argCount(call) == 3) {
    // CURLOPT_USERPWD, CURLOPT_PROXYUSERPWD, CURLOPT_KEYPASSWD, CURLOPT_PASSWORD
    const auto option = constant(unit, arg(call, 1));
    if (option == 10005 || option == 10006 || option == 10026 || option == 10174)
      return {{2, Secret::Password}};
    return {};
  }
  if (const auto it = keyArguments().find(name); it != keyArguments().end() && name != "crypt") {
    std::vector<Use> out;
    for (const size_t i : it->second)
      out.push_back({i, Secret::Key});
    return out;
  }
  return {};
}

/// The same for a call to a function of this unit that hands a parameter on
/// to one of those places.
std::vector<Use> forwardedArguments(const UnitFacts& unit, const Node& call) {
  std::vector<Use> out;
  const Node* fn = definition(unit, call);
  if (!fn)
    return out;
  std::vector<int> parameters;
  for (const Node* k : fn->kids) {
    if (k->kind == Kind::ParmVar)
      parameters.push_back(k->declId);
  }
  // A buffer that the callee may change (it decrypts first) is not the one sent.
  std::set<int> touched;
  const auto uses = [&](const auto& self, const Node& n) -> void {
    if (n.kind == Kind::Call) {
      const std::string name = calleeName(n);
      for (size_t i = 0; i < argCount(n); ++i) {
        bool sinkArgument = false;
        for (const Use& use : secretArguments(unit, n))
          sinkArgument = sinkArgument || use.at == i;
        if (!sinkArgument && !onlyReads(name, i) && !takesConst(n, i))
          touched.insert(bufferDecl(arg(n, i)));
      }
    }
    for (const Node* k : n.kids) {
      if (k)
        self(self, *k);
    }
  };
  uses(uses, *fn->kids.back());
  const auto visit = [&](const auto& self, const Node& n) -> void {
    if (n.kind == Kind::Call) {
      for (const Use& use : secretArguments(unit, n)) {
        const int id = referencedDecl(stripCasts(arg(n, use.at)));
        for (size_t i = 0; id >= 0 && i < parameters.size(); ++i) {
          if (parameters[i] == id && !unit.writes.count(id) && !touched.count(id))
            out.push_back({i, use.kind});
        }
      }
    }
    for (const Node* k : n.kids) {
      if (k)
        self(self, *k);
    }
  };
  visit(visit, *fn->kids.back());
  return out;
}

bool isPlaceholder(const std::string& text) {
  if (text.size() < 3)
    return true;
  const std::string t = lower(text);
  for (const char* word : {"password", "passwd", "secret", "token", "changeme", "example", "dummy",
                           "none", "null", "xxx", "***", "???", "...", "todo", "enter", "your"}) {
    if (t == word || t == std::string(word) + ":" || t == std::string(word) + ": ")
      return true;
  }
  return t.front() == '<' || t.front() == '$' || t.front() == '{' || t.front() == '%' ||
         t.find("xxx") != std::string::npos || t.find("***") != std::string::npos ||
         t.find("enter ") != std::string::npos || t.find("your") == 0;
}

void report(Sink& sink, const FunctionFacts& f, const Node& at, Secret kind,
            const std::string& message) {
  sink.report(f, at, {{kind == Secret::Password ? 259 : 321, 798}, 4, Impact::High, message});
}

/// `Cleartext` false: secrets written in the program. True: passwords that
/// arrive or are kept without protection.
template <bool Cleartext>
void secretsAtCalls(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    std::vector<Use> uses = secretArguments(unit, *call);
    if (uses.empty())
      uses = forwardedArguments(unit, *call);
    // A hash of a written string that becomes a key is a written key.
    if (name == "CryptHashData" && argCount(*call) == 4) {
      for (const Node* c : f.calls) {
        if (calleeName(*c) == "CryptDeriveKey" &&
            referencedDecl(stripCasts(arg(*c, 2))) == referencedDecl(stripCasts(arg(*call, 0))))
          uses = {{1, Secret::Key}};
      }
    }
    for (const Use& use : uses) {
      const Node* a = stripCasts(arg(*call, use.at));
      if (!a)
        continue;
      const std::string what =
          use.kind == Secret::Password ? "password" : "cryptographic key or IV";
      if (const auto text = literalText(a)) {
        if (!Cleartext && !text->empty() && !(use.kind == Secret::Password && isPlaceholder(*text)))
          report(sink, f, *call, use.kind,
                 "a " + what + " written in the program is given to '" + name + "'");
        continue;
      }
      const int id = target(unit, bufferDecl(a));
      if (id < 0)
        continue;
      const Content c = content(unit, f, id);
      if (!Cleartext && c.literal && !c.other) {
        report(sink, f, *call, use.kind,
               "a " + what + " written in the program is given to '" + name + "'");
      } else if (Cleartext && use.kind == Secret::Password && (c.fromSocket || c.fromFile)) {
        // Only when nothing that could decrypt it touched the buffer.
        bool transformed = false;
        for (const Node* other : f.calls) {
          const std::string callee = calleeName(*other);
          for (size_t i = 0; i < argCount(*other); ++i) {
            if (target(unit, bufferDecl(arg(*other, i))) != id)
              continue;
            transformed = transformed || (!onlyReads(callee, i) && i != receivingArgument(callee) &&
                                          other != call && callee != name);
          }
        }
        if (!transformed)
          sink.report(f, *call,
                      {{c.fromSocket ? 319 : 256, 523},
                       3,
                       Impact::Medium,
                       std::string("the password given to '") + name +
                           (c.fromSocket ? "' came over the network unencrypted"
                                         : "' is stored in a file as plain text")});
      }
    }
    // curl_slist_append(h, "Authorization: Bearer 0123...")
    if (!Cleartext && name == "curl_slist_append") {
      if (const auto text = literalText(arg(*call, 1))) {
        const std::string header = lower(*text);
        const size_t space = header.find(' ', 15);
        if (header.rfind("authorization: ", 0) == 0 && space != std::string::npos &&
            text->size() - space > 8 && !isPlaceholder(text->substr(space + 1)))
          report(sink, f, *call, Secret::Password,
                 "the Authorization header holds a credential written in the program");
      }
    }
    // PQconnectdb("... password=secret ...")
    if (!Cleartext && (name == "PQconnectdb" || name == "PQconnectStart")) {
      if (const auto text = literalText(arg(*call, 0))) {
        const size_t at = text->find("password=");
        if (at != std::string::npos) {
          const std::string rest = text->substr(at + 9);
          const std::string value = rest.substr(0, rest.find(' '));
          if (!isPlaceholder(value))
            report(sink, f, *call, Secret::Password,
                   "the connection string holds a password written in the program");
        }
      }
    }
  }
}

// --- variables that are called passwords -----------------------------------

bool namesSecret(const std::string& name) {
  const std::string n = lower(name);
  for (const char* suffix : {"password", "passwd", "_pwd", "secret", "api_key", "apikey",
                             "secret_key", "access_token", "auth_token", "passphrase"}) {
    const std::string s = suffix;
    if (n.size() >= s.size() && n.compare(n.size() - s.size(), s.size(), s) == 0)
      return true;
  }
  return n == "pwd" || n == "pass";
}

/// A string that can be a password: not a label, a path, a key or a format.
bool looksLikeSecret(const std::string& value, const std::string& variable) {
  if (isPlaceholder(value) || lower(value) == lower(variable))
    return false;
  if (value.find(' ') != std::string::npos || value.find('%') != std::string::npos ||
      value.find('/') == 0 || value.front() == '-')
    return false;
  const char last = value.back();
  if (last == ':' || last == '=' || last == '_')
    return false;
  // A lower-case word with separators is the name of a field or option.
  bool plain = true;
  for (const char c : value)
    plain =
        plain && (std::islower(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-');
  return !(plain && (value.find('_') != std::string::npos || value.find('.') != std::string::npos ||
                     lower(value).find("pass") != std::string::npos));
}

void namedSecrets(const UnitFacts& unit, Sink& sink) {
  const auto check = [&](const std::string& function, const Node& decl) {
    if (decl.kind != Kind::Var || decl.kids.empty() || decl.isSystemHeader ||
        !namesSecret(decl.name))
      return;
    const Node* init = stripCasts(decl.kids.back());
    const auto text = literalText(init);
    if (text && looksLikeSecret(*text, decl.name))
      sink.report(function, decl.loc,
                  {{798, 259},
                   2,
                   Impact::Medium,
                   "'" + decl.name + "' is initialised with a password written in the program"});
  };
  const auto visit = [&](const auto& self, const std::string& function, const Node& n) -> void {
    if (n.kind == Kind::Var)
      check(function, n);
    if (n.kind == Kind::Call &&
        isCallTo(&n, {"strcmp", "strncmp", "wcscmp", "wcsncmp", "strcasecmp", "memcmp"})) {
      // Input compared with a written password.
      for (const size_t i : {size_t{0}, size_t{1}}) {
        const Node* a = stripCasts(arg(n, i));
        const auto text = literalText(arg(n, 1 - i));
        const std::string variable =
            a && (a->kind == Kind::DeclRef || a->kind == Kind::MemberRef) ? a->name : "";
        if (!variable.empty() && namesSecret(variable) && text && looksLikeSecret(*text, variable))
          sink.report(function, n.loc,
                      {{259, 798},
                       3,
                       Impact::High,
                       "'" + variable + "' is checked against a password written in the program"});
      }
    }
    for (const Node* k : n.kids) {
      if (k)
        self(self, function, *k);
    }
  };
  const auto globals = [&](const auto& self, const Node& n) -> void {
    if (n.kind == Kind::Var)
      check("", n);
    if (n.kind == Kind::Function)
      return;
    for (const Node* k : n.kids) {
      if (k)
        self(self, *k);
    }
  };
  globals(globals, *unit.tu->root);
  for (const Node* fn : unit.functions)
    visit(visit, fn->name, *fn);
}

} // namespace

bool addCryptoSecretCheckers(analysis::CheckerRegistry& registry) {
  bool ok =
      addChecker(registry, "KGM-SEC-004", "WEAK_CRYPTO", "security", 4, Impact::Medium, weakCrypto);
  ok = addChecker(registry, "KGM-SEC-008", "MISSING_CRYPTO_STEP", "security", 4, Impact::Medium,
                  missingStep) &&
       ok;
  ok =
      addChecker(registry, "KGM-SEC-005", "WEAK_RANDOM", "security", 4, Impact::High, weakRandom) &&
      ok;
  ok = addChecker(registry, "KGM-SEC-006", "HARDCODED_SECRET", "security", 4, Impact::High,
                  secretsAtCalls<false>, namedSecrets) &&
       ok;
  ok = addChecker(registry, "KGM-SEC-007", "CLEARTEXT_SECRET", "security", 3, Impact::Medium,
                  secretsAtCalls<true>) &&
       ok;
  return ok;
}

} // namespace kagami::checkers
