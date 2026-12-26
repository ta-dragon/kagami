# Impl ADR 0001 — Frontend Backend: libclang C API(Phase 0)

| 項目 | 内容 |
|---|---|
| Status | Accepted(Phase 0) |
| Date | 2026-12-25 |
| 関連 | spec `02-architecture` §2(設計決定 D1/D2)、spec `05-roadmap` §5(O2) |

## Context

- 仕様 D1/D2 は「libclang 埋め込み + ASTConsumer(完全 Clang C++ tooling API)→ 自前 TU-IR へ lowering」を規定。
- 2026-12-24 の環境調査:
  - LLVM **23.1.5** 公式 Windows インストーラ(MSVC ビルド、`C:\Program Files\LLVM`)
  - `bin/`: clang 等 + **libclang.dll**
  - `lib/`: **libclang.lib** のみ(LLVM-C、LTO、lldb、omp と計 6 ファイル)
  - `include/`: `clang-c/`(C API。**LLVM 23 では CXCursor/CXType が Index.h に統合**)
  - **`clang/AST/*.h` と Clang C++ ライブラリ群は同梱なし** → ASTConsumer 経路には vcpkg / MSYS2 clang64 / 自前ビルドが必要
- libclang C API(CXCursor)は安定 API であり、cursor ベースの lowering で TU-IR を構築可能。

## Decision

- Phase 0 spike は **libclang C API**(CXCursor ベース lowering)を、仕様と同じ frontend 境界の背後で使う:
  `ClangFrontend::parse(path) -> ParseResult{ ir::TranslationUnit }`
- **TU-IR が分離境界**(D2)なので、将来完全開発ライブラリが揃ったら
  ASTConsumer ベースの `ClangToolingFrontend` を**隣に追加**して切り替えられる。
  同等性はサンプル IR/CFG 回帰テスト( samples/ + tests/)で担保。
- LLVM は `KAGAMI_LLVM_ROOT` 検出(既定 `C:/Program Files/LLVM`)。libclang C API は 23.x 系で安定。

## Known libclang quirks(実測で確定したもの)

| 現象 | 内容 |
|---|---|
| 歴史的な種名 | `ParmDecl`、`StructDecl`/`UnionDecl`/`ClassDecl`(RecordDecl は無い)、`Constructor`/`Destructor`/`ConversionFunction`、`UnaryExpr`(= sizeof/alignof)、`CXXThrowExpr`(ThrowStmt でない)、`CXXAccessSpecifier` |
| ExprStmt が無い | 式文は CompoundStmt 配下に**裸の式 cursor**として現れる |
| ImplicitCastExpr が無い | 暗黙変換は **UnexposedExpr ラッパー**として現れる(構造は保持される。cast 種別の同定は Phase 1 改善) |
| CXXConstructExpr が無い | 構築式は UnexposedExpr として現れる |
| CaseStmt の構造 | children = [case-expr, 最初の文]。以降の文(break 等)は**兄弟** → CFG ビルダーがセグメント平坦化で対処 |
| Template の入れ子 | FunctionTemplate/ClassTemplate が内側 decl を子として持つ場合あり( adopt) |
| TU 言語 | `clang_getCursorLanguage(TU cursor)` が Invalid を返すことがある → 拡張子フォールバック |
| tokenize | `clang_tokenize` は CXIndex ではなく **CXTranslationUnit** を取る |
| CXType | `.kind` は struct メンバ(getter 関数なし)。`CXType_Array` は無く ConstantArray/IncompleteArray/VariableArray/DependentSizedArray のみ |
| visitor | `clang_visitChildren` の visitor は **`enum CXChildVisitResult` を返す**関数ポインタ |
| **bound member function type** | `obj.method`(MemberRefExpr)の `clang_getCursorType` は **CXType_Unexposed + spelling `<bound member function type>`** を返す。この型への **`clang_Type_getSizeOf` はクラッシュ**(0xC000001D)する → size/align クエリを Unexposed ではスキップ |
| **DeclRefExpr/MemberRefExpr に children なし** | LLVM 23 では参照先 decl が子 cursor として露出しない(旧版と異なる)→ **`clang_getCursorDefinition`** で解決(未 lowering の forward 参照はその場で lowering) |
| **式位置に UnexposedExpr ラッパー** | return 演算子・binary 演算子などの式位置で `CXCursor_UnexposedExpr` ラッパーが混入(T-06 で発見: `return a;` = Unexposed[DeclRef])。単一 child のラッパーは透過 → midend 側(`extractValue`)で unwrap。2+ child は Unknown 扱い |
| **SizeOf/AlignOf が error 型でクラッシュ** | 未宣言 identifier 由来のエラー型(=`clang_getCanonicalType` も Unexposed)で `clang_Type_getSizeOf` が 0xC0000005。fuzz 発見 → size/align クエリは **canonical kind のホワイトリスト**( scalar/Pointer/Record/Enum/Array 系/reference のみ)でガード |
| **`clang_tokenize` の range は end 込み** | `[s, e)` の e に乗るトークンも返される(実測)。演算子テキストは「子 cursor 隣接 range + e 位置のトークンで break」で抽出(`opTextAdjacent`)。併せて **operator cursor の `clang_getCursorSpelling` は extent 全体を tokenize するため入れ子式で O(n²)**(sqlite3.c で 37 分→数分) |
| **深い AST でスタックオーバーフロー** | sqlite3.c(25 万行)の lowering 再帰で 0xC00000FD。MSVC 既定 1MB スタックでは不足 → 全 exe に `/STACK:16777216` |

### デバッグ facility

- `KAGAMI_TRACE=1` 環境変数: cursor lowering / type lowering のトレースを stderr へ(上記クラッシュの特定に使用)。
- クラッシュ時: `SetUnhandledExceptionFilter` + Dbghelp によるスタックトレース出力(main.cpp)。

## Consequences

- **(+) インストーラのみで動作**: vcpkg ビルド不要、安定 C API、libclang.dll 同梱で配布容易。
- **(−) cursor _level の忠実度**: 暗黙 cast・構築式が不透明ラッパー、MSVC 独自拡張未モデル化、テンプレート内部は限定的。
- **緩和**: UnexposedExpr/Stmt は children を再帰的に lowering(構造保持)。ギャップは IR ダンプで可視。

## Migration path(Phase 1 以降)

1. 完全 Clang 開発ライブラリを入手(vcpkg `llvm` / MSYS2 clang64 / 自前ビルド)。
2. `ClangToolingFrontend`(ASTConsumer)を `ClangFrontend` と隣接実装。
3. サンプル IR の両バックエンド diff を回帰テスト化 → 忠実度が同等以上になってから既定昇格。