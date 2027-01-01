// src/kagami/engine/link.cpp

#include "engine/link.h"

#include "engine/members.h"
#include "engine/models.h"
#include "engine/pack.h"
#include "engine/program.h"
#include "ir/ir_dump.h" // collectFunctions

#include <algorithm>
#include <iterator>

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

size_t nodes(const ir::Node& n) {
  size_t count = 1;
  for (const ir::Node* k : n.kids) {
    if (k)
      count += nodes(*k);
  }
  return n.lambdaFn ? count + nodes(*n.lambdaFn) : count;
}

/// The external names `n` refers to.
void references(const ir::TranslationUnit& tu, const ir::Node& n, std::set<std::string>& out) {
  if (n.declId >= 0 && (n.kind == K::DeclRef || n.kind == K::MemberRef || n.kind == K::Call ||
                        n.kind == K::Construct)) {
    const auto it = tu.symbols.find(n.declId);
    if (it != tu.symbols.end() && it->second.external)
      out.insert(it->second.name);
  }
  for (const ir::Node* k : n.kids) {
    if (k)
      references(tu, *k, out);
  }
  if (n.lambdaFn)
    references(tu, *n.lambdaFn, out);
}

/// Whether a call of `name` means the library, whatever the project defines.
bool libraryName(const std::string& name) { return findModel(name) || findTransfer(name); }

} // namespace

UnitExport exportUnit(const ir::TranslationUnit& tu, const std::set<const ir::Node*>& incomplete,
                      bool complete) {
  UnitExport out;
  out.complete = complete;
  if (!tu.root)
    return out;
  const std::vector<ir::Node*> fns = ir::collectFunctions(tu);
  const UnitGlobals globals = scanUnitGlobals(tu);
  out.members = memberWrites(fns);
  out.paired = Members::paired(fns);

  std::map<int, const ir::Node*> bodies;
  for (const ir::Node* fn : fns) {
    if (!fn || fn->isSystemHeader)
      continue;
    out.main = out.main || (fn->name == "main" && hasBody(*fn));
    references(tu, *fn, out.used);
    if (followable(*fn, incomplete) && nodes(*fn) <= LinkIndex::kMaxNodes)
      bodies.emplace(fn->declId, fn);
  }
  for (const auto& [decl, g] : globals.vars) {
    const auto symbol = tu.symbols.find(decl);
    if (symbol != tu.symbols.end() && symbol->second.external && (g.written || g.taken))
      out.written.insert(symbol->second.name);
  }

  // What this unit defines for others, then what that needs of the unit's own.
  std::set<std::string> wanted;
  std::map<std::string, int> own; // internal name → declId
  const auto add = [&](int decl, const ir::Symbol& symbol) {
    LinkItem item;
    item.external = symbol.external;
    item.name = symbol.name;
    item.signature = symbol.signature;
    if (const auto fn = bodies.find(decl); fn != bodies.end()) {
      item.code = packNode(tu, *fn->second, item.internals);
    } else {
      const auto g = globals.vars.find(decl);
      if (g == globals.vars.end())
        return;
      const ir::Node& var = *g->second.var;
      // `extern int x;` only declares.
      if (symbol.external && var.hasStaticStorage && var.kids.empty())
        return;
      item.function = false;
      item.known = var.kids.empty() ? !g->second.constant : initializerKnown(tu, var);
      item.fixed = item.known && (g->second.constant ||
                                  (g->second.internal && !g->second.written && !g->second.taken));
      item.code = packNode(tu, var, item.internals);
    }
    wanted.insert(item.internals.begin(), item.internals.end());
    out.items.push_back(std::move(item));
  };
  for (const auto& [decl, symbol] : tu.symbols) {
    if (!symbol.external) {
      own.emplace(symbol.name, decl);
      continue;
    }
    const auto fn = bodies.find(decl);
    if (fn != bodies.end() && (fn->second->name == "main" || libraryName(fn->second->name)))
      continue;
    add(decl, symbol);
  }
  std::set<std::string> done;
  while (!wanted.empty()) {
    const std::string name = *wanted.begin();
    wanted.erase(wanted.begin());
    const auto it = own.find(name);
    if (done.insert(name).second && it != own.end())
      add(it->second, tu.symbols.at(it->second));
  }
  return out;
}

void LinkIndex::set(size_t unit, UnitExport offered) {
  size_t bytes = 0;
  std::erase_if(offered.items, [&](const LinkItem& item) {
    bytes += item.code.size();
    return bytes > kMaxUnitBytes;
  });
  units_[unit] = std::move(offered); // each thread its own element
}

void LinkIndex::seal(size_t maxBytes) {
  external_.clear();
  writers_.clear();
  memberWriters_.clear();
  internal_.assign(units_.size(), {});
  size_t bytes = 0;
  bool complete = true, main = false;
  for (size_t u = 0; u < units_.size(); ++u) {
    UnitExport& unit = units_[u];
    std::erase_if(unit.items, [&](const LinkItem& item) {
      bytes += item.code.size();
      return bytes > maxBytes;
    });
    complete = complete && unit.complete;
    main = main || unit.main;
    for (const std::string& name : unit.written)
      writers_[name].insert(u);
    for (const std::string& name : unit.members)
      memberWriters_[name].insert(u);
    for (const LinkItem& item : unit.items) {
      if (item.external)
        external_[item.name].push_back({u, &item});
      else
        internal_[u].emplace(item.name, &item);
    }
  }
  closed_ = complete && main;
}

std::string LinkIndex::closure(const Found& found) const {
  std::string out = found.item->code;
  std::set<std::string> done;
  std::set<std::string> todo = found.item->internals;
  while (!todo.empty()) {
    const std::string name = *todo.begin();
    todo.erase(todo.begin());
    if (!done.insert(name).second)
      continue;
    out += '\n' + name + '\n';
    const auto it = internal_[found.unit].find(name);
    if (it == internal_[found.unit].end())
      continue;
    out += it->second->code;
    todo.insert(it->second->internals.begin(), it->second->internals.end());
  }
  return out;
}

std::optional<LinkIndex::Found> LinkIndex::external(const std::string& name,
                                                    const std::string& signature) const {
  const auto it = external_.find(name);
  if (it == external_.end())
    return std::nullopt;
  const std::vector<Found>& all = it->second;
  // The same source in several units is one definition.
  const auto one = [&](const std::vector<Found>& some) -> std::optional<Found> {
    if (some.empty())
      return std::nullopt;
    if (some.size() > 1) {
      const std::string first = closure(some.front());
      for (size_t i = 1; i < some.size(); ++i) {
        if (closure(some[i]) != first)
          return std::nullopt;
      }
    }
    return some.front();
  };
  if (const auto found = one(all))
    return found;
  std::vector<Found> fitting;
  std::copy_if(all.begin(), all.end(), std::back_inserter(fitting),
               [&](const Found& f) { return f.item->signature == signature; });
  return one(fitting);
}

std::optional<LinkIndex::Found> LinkIndex::internal(size_t unit, const std::string& name) const {
  const auto it = internal_[unit].find(name);
  if (it == internal_[unit].end())
    return std::nullopt;
  return Found{unit, it->second};
}

bool LinkIndex::neverWritten(const std::string& name) const {
  return closed_ && !writers_.count(name);
}

bool LinkIndex::writtenByOthers(const std::string& key, size_t unit) const {
  const auto it = memberWriters_.find(key);
  return it != memberWriters_.end() && (it->second.size() > 1 || !it->second.count(unit));
}

std::vector<size_t> LinkIndex::dependencies(size_t unit) const {
  std::set<size_t> out;
  for (const std::string& name : units_[unit].used) {
    if (const auto it = external_.find(name); it != external_.end()) {
      for (const Found& f : it->second)
        out.insert(f.unit);
    }
    if (const auto it = writers_.find(name); it != writers_.end())
      out.insert(it->second.begin(), it->second.end());
  }
  // A pairing of this unit stands only while no other one writes its members.
  for (const std::string& name : units_[unit].paired) {
    if (const auto it = memberWriters_.find(name); it != memberWriters_.end())
      out.insert(it->second.begin(), it->second.end());
  }
  out.erase(unit);
  return {out.begin(), out.end()};
}

} // namespace kagami::engine
