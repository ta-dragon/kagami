// src/kagami/engine/pack.cpp
//
// Layout: strings, types (each after the ones it refers to), declarations,
// then the node tree in pre-order. Numbers are varints; 0 is "none" for string,
// type and declaration references, which count from 1.

#include "engine/pack.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <vector>

namespace kagami::engine {

namespace {

using K = ir::Node::Kind;

enum NodeFlag : std::uint64_t {
  kImplicit = 1u << 0,
  kEntry = 1u << 1,
  kExported = 1u << 2,
  kInternalLinkage = 1u << 3,
  kVirtual = 1u << 4,
  kNoReturn = 1u << 5,
  kUnevaluated = 1u << 6,
  kSystemHeader = 1u << 7,
  kArrayForm = 1u << 8,
  kNonZeroOffset = 1u << 9,
  kPlacement = 1u << 10,
  kStaticStorage = 1u << 11,
  kLineNumber = 1u << 12,
  kHasInt = 1u << 13,
  kHasFloat = 1u << 14,
  kHasSize = 1u << 15,
  kHasLambda = 1u << 16,
  kEnumRef = 1u << 17, ///< a DeclRef of an enum constant: its value follows
};

void put(std::string& out, std::uint64_t v) {
  while (v >= 0x80) {
    out += static_cast<char>((v & 0x7f) | 0x80);
    v >>= 7;
  }
  out += static_cast<char>(v);
}

void putSigned(std::string& out, long long v) {
  put(out, (static_cast<std::uint64_t>(v) << 1) ^ static_cast<std::uint64_t>(v >> 63));
}

class Packer {
 public:
  Packer(const ir::TranslationUnit& tu, std::set<std::string>& internals)
      : tu_(tu), internals_(internals) {}

  std::string pack(const ir::Node& root) {
    locals(root);
    node(root);
    std::string out;
    put(out, strings_.size());
    std::vector<const std::string*> ordered(strings_.size());
    for (const auto& [text, id] : strings_)
      ordered[id - 1] = &text;
    for (const std::string* text : ordered) {
      put(out, text->size());
      out += *text;
    }
    put(out, typeCount_);
    out += types_;
    put(out, declCount_);
    out += decls_;
    out += body_;
    return out;
  }

 private:
  std::uint64_t text(const std::string& s) {
    if (s.empty())
      return 0;
    return strings_.emplace(s, strings_.size() + 1).first->second;
  }

  /// Spelled the same however the unit reached the file.
  std::uint64_t file(const std::string& path) {
    auto [it, added] = files_.emplace(path, std::string());
    if (added && !path.empty())
      it->second = std::filesystem::path(path).lexically_normal().string();
    return text(it->second);
  }

  std::uint64_t type(const ir::Type* t) {
    if (!t)
      return 0;
    const auto [it, added] = typeIds_.emplace(t, 0);
    if (!added)
      return it->second; // 0 while it is being written
    const std::uint64_t pointee = type(t->pointee), element = type(t->elementType),
                        result = type(t->returnType), base = type(t->base);
    std::vector<std::uint64_t> params;
    for (const ir::Type* p : t->paramTypes)
      params.push_back(type(p));
    put(types_, static_cast<std::uint64_t>(t->kind));
    put(types_, static_cast<std::uint64_t>(t->canonicalKind));
    put(types_, text(t->name));
    put(types_, text(t->spelling));
    put(types_, pointee);
    put(types_, element);
    put(types_, t->arraySize ? *t->arraySize + 1 : 0);
    put(types_, result);
    put(types_, params.size());
    for (const std::uint64_t p : params)
      put(types_, p);
    put(types_, base);
    put(types_, t->sizeBytes);
    put(types_, t->alignBytes);
    put(types_, t->bitWidth);
    put(types_, (t->isSigned ? 1u : 0u) | (t->isPointer ? 2u : 0u) | (t->isPod ? 4u : 0u) |
                    (t->isUnion ? 8u : 0u));
    const std::uint64_t id = ++typeCount_;
    typeIds_[t] = id;
    return id;
  }

  /// Declarations written inside the node: theirs, whatever their linkage.
  void locals(const ir::Node& n) {
    if (n.kind == K::ParmVar || (n.kind == K::Var && !n.hasStaticStorage))
      own_.insert(n.declId);
    for (const ir::Node* k : n.kids) {
      if (k)
        locals(*k);
    }
    for (const ir::Node* k : n.localMethods)
      locals(*k);
    if (n.lambdaFn)
      locals(*n.lambdaFn);
  }

  std::uint64_t decl(int declId) {
    if (declId < 0)
      return 0;
    const auto [it, added] = declIds_.emplace(declId, declCount_ + 1);
    if (!added)
      return it->second;
    ++declCount_;
    PackedDecl d;
    const auto symbol = own_.count(declId) ? tu_.symbols.end() : tu_.symbols.find(declId);
    if (symbol != tu_.symbols.end()) {
      d.kind = symbol->second.external ? PackedDecl::Kind::External : PackedDecl::Kind::Internal;
      d.name = symbol->second.name;
      if (symbol->second.external)
        d.signature = symbol->second.signature;
      else
        internals_.insert(d.name);
    } else if (const auto field = tu_.fieldNames.find(declId); field != tu_.fieldNames.end()) {
      d.kind = PackedDecl::Kind::Field;
      d.name = field->second;
    }
    put(decls_, static_cast<std::uint64_t>(d.kind));
    put(decls_, text(d.name));
    put(decls_, text(d.signature));
    return it->second;
  }

  /// The enum constant `n` names, if it names one.
  const ir::Node* enumerator(const ir::Node& n) const {
    if (n.kind != K::DeclRef || n.refId < 0 || !tu_.arena)
      return nullptr;
    const ir::Node* d = tu_.arena->node(n.refId);
    return d && d->kind == K::EnumConstant && d->intValue ? d : nullptr;
  }

  void list(const std::vector<ir::Node*>& nodes) {
    put(body_, nodes.size());
    for (const ir::Node* k : nodes) {
      put(body_, k ? 1 : 0);
      if (k)
        node(*k);
    }
  }

  void node(const ir::Node& n) {
    const ir::Node* constant = enumerator(n);
    std::uint64_t flags = 0;
    const auto flag = [&](bool on, NodeFlag f) { flags |= on ? f : 0; };
    flag(n.isImplicit, kImplicit);
    flag(n.isEntry, kEntry);
    flag(n.isExported, kExported);
    flag(n.isInternal, kInternalLinkage);
    flag(n.isVirtual, kVirtual);
    flag(n.isNoReturn, kNoReturn);
    flag(n.isUnevaluated, kUnevaluated);
    flag(n.isSystemHeader, kSystemHeader);
    flag(n.isArrayForm, kArrayForm);
    flag(n.nonZeroOffset, kNonZeroOffset);
    flag(n.isPlacement, kPlacement);
    flag(n.hasStaticStorage, kStaticStorage);
    flag(n.isLineNumber, kLineNumber);
    flag(n.intValue.has_value(), kHasInt);
    flag(n.floatValue.has_value(), kHasFloat);
    flag(n.sizeValue.has_value(), kHasSize);
    flag(n.lambdaFn != nullptr, kHasLambda);
    flag(constant != nullptr, kEnumRef);

    put(body_, static_cast<std::uint64_t>(n.kind));
    put(body_, flags);
    put(body_, file(n.loc.file));
    put(body_, n.loc.line);
    put(body_, n.loc.col);
    put(body_, n.loc.offset);
    put(body_, text(n.name));
    put(body_, text(n.method));
    put(body_, text(n.identity));
    put(body_, text(n.opSpelling));
    put(body_, text(n.stringValue));
    put(body_, type(n.type));
    if (n.intValue)
      putSigned(body_, *n.intValue);
    if (n.floatValue) {
      char bytes[sizeof(double)];
      std::memcpy(bytes, &*n.floatValue, sizeof(double));
      body_.append(bytes, sizeof(double));
    }
    if (n.sizeValue)
      putSigned(body_, *n.sizeValue);
    putSigned(body_, n.fieldOffset);
    put(body_, n.endOffset);
    put(body_, constant ? 0 : decl(n.declId));
    if (constant)
      putSigned(body_, *constant->intValue);
    list(n.kids);
    list(n.unevaluatedKids);
    list(n.localMethods);
    list(n.refCaptures);
    if (n.lambdaFn)
      node(*n.lambdaFn);
  }

  const ir::TranslationUnit& tu_;
  std::set<std::string>& internals_;
  std::map<std::string, std::uint64_t> strings_;
  std::map<std::string, std::string> files_;
  std::map<const ir::Type*, std::uint64_t> typeIds_;
  std::map<int, std::uint64_t> declIds_;
  std::set<int> own_;
  std::uint64_t typeCount_ = 0, declCount_ = 0;
  std::string types_, decls_, body_;
};

class Unpacker {
 public:
  Unpacker(const std::string& code, ir::Arena& arena,
           const std::function<int(const PackedDecl&)>& declare)
      : code_(code), arena_(arena), declare_(declare) {}

  ir::Node* unpack() {
    strings_.resize(1);
    for (std::uint64_t n = get(); n > 0; --n) {
      const size_t size = get();
      strings_.push_back(code_.substr(at_, size));
      at_ += size;
    }
    types_.push_back(nullptr);
    for (std::uint64_t n = get(); n > 0; --n)
      types_.push_back(type());
    decls_.push_back(-1);
    for (std::uint64_t n = get(); n > 0; --n) {
      PackedDecl d;
      d.kind = static_cast<PackedDecl::Kind>(get());
      d.name = text();
      d.signature = text();
      decls_.push_back(declare_(d));
    }
    return node();
  }

 private:
  std::uint64_t get() {
    std::uint64_t v = 0;
    for (int shift = 0; at_ < code_.size(); shift += 7) {
      const auto byte = static_cast<unsigned char>(code_[at_++]);
      v |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
      if (!(byte & 0x80))
        break;
    }
    return v;
  }

  long long getSigned() {
    const std::uint64_t v = get();
    return static_cast<long long>((v >> 1) ^ (~(v & 1) + 1));
  }

  std::string text() { return strings_[get()]; }

  ir::Type* type() {
    ir::Type* t = arena_.makeType(static_cast<ir::Type::Kind>(get()));
    t->canonicalKind = static_cast<ir::Type::Kind>(get());
    t->name = text();
    t->spelling = text();
    t->pointee = types_[get()];
    t->elementType = types_[get()];
    if (const std::uint64_t size = get())
      t->arraySize = size - 1;
    t->returnType = types_[get()];
    for (std::uint64_t n = get(); n > 0; --n)
      t->paramTypes.push_back(types_[get()]);
    t->base = types_[get()];
    t->sizeBytes = static_cast<unsigned>(get());
    t->alignBytes = static_cast<unsigned>(get());
    t->bitWidth = static_cast<unsigned>(get());
    const std::uint64_t flags = get();
    t->isSigned = flags & 1;
    t->isPointer = flags & 2;
    t->isPod = flags & 4;
    t->isUnion = flags & 8;
    return t;
  }

  void list(std::vector<ir::Node*>& nodes) {
    for (std::uint64_t n = get(); n > 0; --n)
      nodes.push_back(get() ? node() : nullptr);
  }

  ir::Node* node() {
    const auto kind = static_cast<K>(get());
    const std::uint64_t flags = get();
    ir::SourceLocation loc;
    loc.file = text();
    loc.line = static_cast<unsigned>(get());
    loc.col = static_cast<unsigned>(get());
    loc.offset = static_cast<unsigned>(get());
    ir::Node* n = arena_.makeNode(kind, loc);
    n->name = text();
    n->method = text();
    n->identity = text();
    n->opSpelling = text();
    n->stringValue = text();
    n->type = types_[get()];
    if (flags & kHasInt)
      n->intValue = getSigned();
    if (flags & kHasFloat) {
      double value = 0;
      if (at_ + sizeof(double) <= code_.size())
        std::memcpy(&value, code_.data() + at_, sizeof(double));
      at_ += sizeof(double);
      n->floatValue = value;
    }
    if (flags & kHasSize)
      n->sizeValue = getSigned();
    n->fieldOffset = getSigned();
    n->endOffset = static_cast<unsigned>(get());
    n->declId = decls_[get()];
    if (flags & kEnumRef) {
      ir::Node* constant = arena_.makeNode(K::EnumConstant, loc);
      constant->name = n->name;
      constant->intValue = getSigned();
      n->refId = constant->id;
    }
    n->isImplicit = flags & kImplicit;
    n->isEntry = flags & kEntry;
    n->isExported = flags & kExported;
    n->isInternal = flags & kInternalLinkage;
    n->isVirtual = flags & kVirtual;
    n->isNoReturn = flags & kNoReturn;
    n->isUnevaluated = flags & kUnevaluated;
    n->isSystemHeader = flags & kSystemHeader;
    n->isArrayForm = flags & kArrayForm;
    n->nonZeroOffset = flags & kNonZeroOffset;
    n->isPlacement = flags & kPlacement;
    n->hasStaticStorage = flags & kStaticStorage;
    n->isLineNumber = flags & kLineNumber;
    list(n->kids);
    list(n->unevaluatedKids);
    list(n->localMethods);
    list(n->refCaptures);
    if (flags & kHasLambda)
      n->lambdaFn = node();
    return n;
  }

  const std::string& code_;
  size_t at_ = 0;
  ir::Arena& arena_;
  const std::function<int(const PackedDecl&)>& declare_;
  std::vector<std::string> strings_;
  std::vector<ir::Type*> types_;
  std::vector<int> decls_;
};

} // namespace

std::string packNode(const ir::TranslationUnit& tu, const ir::Node& node,
                     std::set<std::string>& internals) {
  return Packer(tu, internals).pack(node);
}

ir::Node* unpackNode(const std::string& code, ir::Arena& arena,
                     const std::function<int(const PackedDecl&)>& declare) {
  return Unpacker(code, arena, declare).unpack();
}

} // namespace kagami::engine
