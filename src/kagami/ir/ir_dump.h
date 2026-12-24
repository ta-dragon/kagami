// KAGAMI — IR dumping and lookup helpers.

#pragma once

#include "ir/ir.h"

#include <string>
#include <string_view>
#include <vector>

namespace kagami::ir {

/// Human-readable tree dump (text).
std::string dumpText(const TranslationUnit& tu);

/// JSON dump (hand-rolled, no dependency).
std::string dumpJson(const TranslationUnit& tu);

/// All Function nodes anywhere under the TU root (namespaces included).
std::vector<Node*> collectFunctions(const TranslationUnit& tu);

/// First decl node with the given name (searched recursively, namespaces
/// included). Decl kinds only.
Node* findDecl(const TranslationUnit& tu, std::string_view name);

/// Display string for a type (spelling when available, else kind name).
std::string typeToString(const Type* t);

/// Pre-order walk collecting all nodes (for tests / generic passes).
std::vector<Node*> walkPreorder(Node* root);

} // namespace kagami::ir