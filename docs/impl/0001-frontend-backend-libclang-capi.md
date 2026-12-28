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
| **VarDecl の子は初期化子だけではない** | 配列長 `int a[2]`、`decltype(e)` の式も子に現れる(T-74)。`clang_Cursor_getVarDeclInitializer` が非 null のとき**最後の式の子**が初期化子。他は評価されない式として `unevaluatedKids` へ |
| **lambda の子** | 明示キャプチャは `VariableRef`、値キャプチャ・init-capture の初期化式は裸の式。参照キャプチャは式を持たない(既定 `[&]` は子に何も出ない)→ 導入子のトークンと本体の参照先から復元。init-capture の式は**演算子が落ちて平坦化**される(`[r=1/d]` は `1` と `d` だけ) |
| **new/delete の形を問う API がない** | 配列形・placement 形はトークンから判定(マクロ展開内では既定の非配列・非 placement) |
| **range-for のループ変数** | `VarDecl` の子に合成された `*__begin1` が現れる → 取り込まず `ImplicitValueInit` を与える |
| **特殊化の実引数** | `struct X<false>` の実引数式は record cursor の直接の子 |
| **式 cursor の同一性** | 到達経路で `data[0]`(親 decl)が変わる → 照合は `data[1]`(Stmt*)と kind。decl は canonical cursor の `data[0]` を ID の鍵にする |
| **noreturn** | 判定 API がない(`clang_getCursorAvailability` は無関係)。`__attribute__((noreturn))` と `__declspec(noreturn)` は**関数型の綴り**の末尾に出るだけで属性子も pretty print にも出ないことがある。`_Noreturn` と `[[noreturn]]` は型に出ず、属性子(トークンはマクロ経由だと空)+ `clang_getCursorPrettyPrinted` で確認する。属性を持つ再宣言はどれか 1 つなので declId 単位で合成してから DeclRef に反映 |
| **マクロ展開内のリテラル** | `clang_tokenize` が空、または定義位置からの余分なトークンを返し、`IntegerLiteral.intValue` が信用できない(C の stdbool `true` は 0 になる)。CFG の定数条件はトークンが数字で始まる場合だけ採用 |
| **演算子種** | `clang_getCursorBinaryOperatorKind` / `UnaryOperatorKind`(T-74 でトークン切り出しを廃止。上の tokenize 行の回避策は不要になった) |

### デバッグ facility

- `KAGAMI_TRACE=1` 環境変数: cursor lowering / type lowering のトレースを stderr へ(上記クラッシュの特定に使用)。
- クラッシュ時: `SetUnhandledExceptionFilter` + Dbghelp によるスタックトレース出力(main.cpp)。

## Consequences

- **(+) インストーラのみで動作**: vcpkg ビルド不要、安定 C API、libclang.dll 同梱で配布容易。
- **(−) cursor _level の忠実度**: 暗黙 cast・構築式が不透明ラッパー、MSVC 独自拡張未モデル化、テンプレート内部は限定的。
- **緩和**: 未対応の cursor 種も children を必ず lowering し(T-74)、種ごとの件数を `TranslationUnit::unhandledKinds`、取りこぼした式・文の数を `droppedChildren`(期待値 0)に記録する。

## Migration path(Phase 1 以降)

1. 完全 Clang 開発ライブラリを入手(vcpkg `llvm` / MSYS2 clang64 / 自前ビルド)。
2. `ClangToolingFrontend`(ASTConsumer)を `ClangFrontend` と隣接実装。
3. サンプル IR の両バックエンド diff を回帰テスト化 → 忠実度が同等以上になってから既定昇格。