# 鏡 (KAGAMI) 仕様書 — 02. アーキテクチャ

---

## 0. 全体像

```
                ┌────────────────────────────────────────────────────────────┐
                │  ユーザー接点: kagami CLI │ Web ダッシュボード │ VS Code  │
                └───────────────┬────────────────────────┬───────────────────┘
                                │                        │
┌───────────────────────────────▼────────────────────────▼───────────────────┐
│ ⑦ Orchestration: Snapshot Manager │ Scheduler │ Policy/Quality Gate      │
│    (capture→parse→analyze→store→report の制御、増分・並列・memory budget) │
└───────────────────────────────┬─────────────────────────────────────────── ┘
                                │
┌───────────────────────────────▼─────────────────────────────────────────── ┐
│ ① Capture            │ ② Frontend            │ ③ Mid-end (鏡コア)          │
│  build 傍受/          │  libclang 埋め込み     │  TU-IR / 記号表 /           │
│  compile DB 読込      │  AST+Sema → lowering  │  CFG / SSA / CallGraph /   │
│  TU マニフェスト      │  error recovery        │  LinkGraph / Summary       │
└───────────────────────┴────────────┬──────────┴──────────────┬─────────────┘
                                     │                         │
                    ┌────────────────▼─────────────────────────▼────────────┐
                    │ ④ Analysis Engines                                   │
                    │  記号実行(パスセンシティブ) │ データフロー │ 値域/オーバーフロー │
                    │  メモリモデル │ テイント │ Lint ルール │ メトリクス │ 並行  │
                    └────────────────────────┬─────────────────────────────┘
                                             │
                    ┌────────────────────────▼─────────────────────────────┐
                    │ ⑤ Checkers: Defect Checker │ Rule Checker │ Plugin │
                    └────────────────────────┬─────────────────────────────┘
                                             │
┌────────────────────────────────────────────▼───────────────────────────────┐
│ ⑥ Backend: Defect DB (SQLite) │ Snapshot Store (コンテンツアドレス)         │
│    Fingerprint/State/Suppression/Baseline │ Reports (HTML/SARIF/JSON)     │
│    REST API + Dashboard                                                   │
└─────────────────────────────────────────────────────────────────────────────┘
```

データフロー:

1. **Capture**: ビルドを傍受(または compile DB 読込)し、TU マニフェスト+コンパイルオプションをスナップショット領域に記録。
2. **Frontend**: 各 TU を libclang で構文解析→自前 IR に lowering。
3. **Mid-end**: IR から CFG/SSA を構築し、TU 横断インデックス(リンクグラフ)を作成。
4. **Engines/Checkers**: 各関数・TU に対して checker を実行し、defect(イベント列+integrity)を生成。
5. **Backend**: SQLite に保存、前 snapshot と fingerprint 突合で状態決定、レポート/ダッシュボードへ。

---

## 1. ① Capture サブシステム

### 1.1 取り込みモード

| モード | 入力 | 用途 |
|---|---|---|
| `build` | `kagami build -- make -j8` 等 | 本番。ビルド実物を傍受して正確な TU 情報を記録 |
| `compile-db` | `compile_commands.json` | CMake/Ninja/Bear 生成物から。最速の導入経路 |
| `scan` | ディレクトリ指定 | compile DB 無しのフォールバック。単独 TU 推定で解析 |

### 1.2 ビルド傍受の実現

- **ラッパ方式**(既定): `kagami build` が子プロセスとしてビルドを起動し、`kagami-cl`(cl/gcc/clang 偽装)を PATH 先頭に置く。ラッパは実コンパイラの完全な引数+環境を記録し、実コンパイラへ透過的に転送。
- **フック方式**(ネイティブ): CMake `CMAKE_EXPORT_COMPILE_COMMANDS`、MSBuild logger、Ninja `-d keeprsp`、Bazel aquery から復元。
- 記録するもの: 実行コマンド全文、カレントディレクトリ、インクルード探索結果(解決されたヘッダパス)、定義マクロ、出力オブジェクトパス、コンパイラ種別/バージョン、ターゲット(triple)。
- **除外**: テスト/ベンチ/コードジェネレータ TU は project 設定でマニフェストから除外(解析対象 T U 一覧 `analysis-tu-list`)。

### 1.3 TU マニフェスト(`snapshot/capture/manifest.json`)

```json
{
  "version": 1,
  "toolchain": { "id": "clang", "version": "19.1.0", "target": "x86_64-pc-windows-msvc" },
  "compilationUnits": [
    {
      "id": "tu-0001",
      "source": "src/core/parser.c",
      "language": "c",
      "std": "c11",
      "command": "clang -c src/core/parser.c -o build/core/parser.o -Iinclude ...",
      "defines": ["NDEBUG=1"],
      "includes": ["include/parser.h", "include/util.h"],
      "output": "build/core/parser.o",
      "isGenerated": false
    }
  ]
}
```

---

## 2. ② Frontend(libclang 埋め込み)

### 2.1 方式: libclang ライブラリ + ASTConsumer

- LLVM/Clang を**ライブラリとして埋め込み**(別プロセス起動しない)。`clang::ToolInvocation` 相当のdriver を自前実装し、`ASTFrontendAction`/`ASTConsumer` で TU ごとのコールバックを取る。
- lowering: Clang AST/Sema → 自前 TU-IR。これにより checker 層は Clang API への直接依存から解放される(Clang アップグレードの影響を低減)。
- 各 TU ごとに独立した `CompilerInstance`(PCH は TU 間で共有可)。

### 2.2 堅牢性(error recovery)

- 解析 diagnostics を捕捉し、`RecoveredDiag` として manifest 側に保存(解析続行の判定材料)。
- 未解決 `DeclRefExpr`/`MemberExpr` は `UnresolvedRef` ノードとして IR に残し、型推定(整数 0 既定、呼び出し先不明の関数)で解析を継続。
- 再帰 Explode 上限、プリプロセッサ深度上限、巨大マクロの展開打ち切り。

### 2.3 マクロと条件分岐

- 関数型マクロは展開候補として記録(lint 解析用)。実効コードは capture 時の define 構成で確定。
- `__FILE__/__LINE__` は capture 情報の実ソース位置に正規化(マクロ展開位置でズレない)。

### 2.4 フロントエンドの限界と扱い(文書化)

- 完全な意味解析は Clang セマンティクスに依存 → **コンパイルが完全に成立しないコードは部分解析**(FR-CAP-004)。
- MSVC 独自拡張(`__declspec`、MFC 等)は P2 でモデル化。未知拡張は「無視+警告」に統一。

---

## 3. ③ ミドルエンド(鏡コア)

### 3.1 TU-IR

- 文/式の正規化ツリー。Clang の `SourceLocation`・`Type`・`Decl` を IR の `Symbol`/`TypeId`/`SourcePos` に写像(元位置への逆参照を保持)。
- 型: 基本型/配列/ポインタ/関数型/struct/union/enum/record layout(オフセット・パディング)/テンプレートインスタンス。
- 修飾名: C++ ABI 互換の mangled name を出力(リンクグラフ・要約のキー)。

### 3.2 記号表・グローバルインデックス

```
[Per-TU Symbol Table]──lowering──▶ [TU-IR]
                                        │
[Project Index]◀──export(定義・参照)────┘
  - FunctionDef/GlobalVar/TypeDef の所在 TU
  - weak/inline/COMDAT の解決
  - テンプレートインスタンス集合
  - LinkGraph(extern 参照と定義の対応)
```

- 解決しないシンボルは `UndefinedSymbol` として登録し、呼び出し先推定(VTA)に利用。

### 3.3 CFG

- 領域(structured region)+ 例外 edge + cleanup path。`goto`/ラベルは非構造化のまま保持(後続の構造化は任意のパス)。
- 特殊ノード: `Entry`/`Exit`/`Unreachable`/`Cleanup`(RAII 破棄)/`Catch`/`Throw`/`Longjmp`。
- 各 CFG edge に条件式(`Cond`)を添付(分岐条件の伝搬に使用)。

### 3.4 SSA とデータフロー

- φ ノード挿入、dominator ツリー、post-dominator、loop 構造(自然ループ検出)。
- 解析: reaching definitions、use-def、live、定数伝播、区間解析(NULL/値域/符号)、definite assignment。

### 3.5 呼び出しグラフと points-to

- 静的 CALLGRAPH + 間接呼び出し候補(VTA ライト: field/heap オブジェクトの points-to 集合)。
- 再帰は Tarjan 的 SCC でグループ化し、要約の固定点反復で処理。

### 3.6 関数要約(Interprocedural Summary)

要約が持つもの(例):

| 属性 | 例 |
|---|---|
| 返り値の NULL 性 | `mayBeNull` / `neverNull` / `alwaysNull` |
| 引数の状態 | 所有権取得(消費)、解放、テイント伝搬(引数→返り値/出力引数) |
| 副作用 | グローバル書き込み、errno 設定、I/O |
| 例外 | 送出集合 / 伝搬(他引数・返り値への伝播) |
| 数値効果 | 返り値の値域(引数から) |

- 要約は**スナップショットに保存**し、増分解析で dirty TU の要約のみ再計算(FR-MID-006、FR-DB-003)。

---

### 3.7 Library 挙動モデル

エンジン共通のセマンティックデータ(cppcheck の `.cfg` / 各種ツールの関数知識ベースに相当)。

| 属性 | 例 |
|---|---|
| format strings | printf 系(書式引数 index、varargs 位置、変換→引数マップ) |
| memory | 確保関数(返り値の所有権、サイズ引数、解放/realloc 対応)、コンテナ/RAII 挙動 |
| 規約 | 失敗時 NULL 返却、errno 設定、pure/副作用なし、alias |
| taint | source/sink/sanitizer 役割(§4.3 テイントエンジンに供給) |
| platform | sizeof(int/long/pointer)、型幅、API 可否(Platform Profile 別) |

- 格納: `.kagami/libraries/*.yaml`。組み込みモデル: libc、libstdc++/libc++、win32、pthread、よくある OSS(curl、sqlite3、zlib、openssl サブセット)。
- cppcheck `.cfg` を import 可能(`kagami libs import <file.cfg>`)。
- 詳細: `06-oss-parity.md` §8。

---

## 4. ④ Analysis Engines

### 4.1 記号実行エンジン(パスセンシティブ)

```
State = (変数環境: 値/NULL性/値域/所有権/テイント,
         分岐条件の解,
         パス履歴(イベント列),
         深さ・経路カウンタ)

loop:
  状態を CFG 上で伝搬(分岐ごとに2状態)
  同一条件で合流したら状態マージ
  経路上限(既定 100,000)・深さ上限(既定 1,000,000 step)・反復上限
  上限到達時は「部分結果+打ち切り通知」を記録(報告に含める)
```

- checker はこのエンジンに「参照時・解放時・条件分岐時」などのフックを登録して評価する(Coverity の checker インタフェース相当)。
- **イベント列**: 各フックが `Event{kind, symbol, value, location}` を積む。defect はイベント列+integrity で表現される。

### 4.2 Integrity Level の算出

| Level | 意味 | 例 |
|---|---|---|
| 4 | ほぼ確定(分岐の双方が解析可能で条件が明白) | `p=NULL; if(p) *p;` |
| 3 | 高い(条件式に検査の痕跡がある) | `p=malloc(); if(!p) return; ...; if(p){...}` の分岐失敗 |
| 2 | 中程度(推定) | ポインタの値が実行時不定で検査が形だけ存在 |
| 1 | 低い(推定が弱い) | 他 TU/要約経由の推定 |

- 設定 `--min-integrity` で報告下限。

### 4.3 テイントエンジン

```
[Taint Sources] ──▶ [伝搬(式・代入・引数・戻り値・コンテナ)] ──▶ [Taint Sinks]
                          ▲
                          └── [Sanitizers: 検証・エスケープ・値域制限]
```

- 宣言的モデル(YAML)+ C++ plugin 拡張。関数間は要約経由で伝搬。
- 検出は「source→sink の経路(イベント列)+ 経路上の sanitize 有無」で報告。

### 4.4 Lint/Style/Rule エンジン

3 層 visitor(cppcheck / clang-tidy 同等機能をここが処理):

| 層 | 入力 | 得意なチェック | 速度 |
|---|---|---|---|
| Token | ソーストークン列 | 命名規則、マジックナンバー、インクルード衛生、インデント(任意) | 最速 |
| AST | TU-IR | 未使用、冗長、型変換、モダナイズ、簡略化 | 速 |
| CFG/データフロー | CFG+SSA+要約 | duplicateBranch、unknownEvaluationOrder、constness、一部ルール | 中 |

- Rule Checker は AST/CFG への visitor として実行(記号実行エンジン不要のルールはここで処理)。
- 一部ルールはデータフロー/要約を参照(例: 引数が NULL になりうる関数への `assert` 欠如)。
- **未使用関数**: プロジェクト全体到達性(エントリポイント・export・vtable・エクスポート記号から到達しない関数)で判定。
- **Fix-it 出力**: fix 可能 checker(STY/MOD 系)はイベントとともにテキスト編集を出力(§5.4)。
- スタイルパス単体(記号実行なし)はフル解析の ≥ 5 倍(NFR-PERF)。scan モード(ビルド非依存)でも Token/AST 層は動作。
- 詳細: `06-oss-parity.md` §4。

### 4.5 メトリクスエンジン

- CFG/IR から CC、NPATH、Halstead、保守性指数、コメント率、fan-in/out、継承深さを算出。関数・ファイル・プロジェクト単位で集計。

---

## 5. ⑤ Checker 層

### 5.1 階層

```
Checker (interface)
 ├─ DefectChecker  … 記号実行/データフロー/メモリ/テイント/並行 を利用
 ├─ RuleChecker    … AST/CFG visitor(標準ルール、カスタムルール)
 └─ MetricChecker  … 集計
```

### 5.2 Checker SDK(公開 API)

```cpp
namespace kagami::checker {

class Checker {
 public:
  virtual CheckerMeta meta() const = 0;          // id, kind, taxonomy(CWE等)
  virtual void onFunction(FunctionCtx&) {}       // フック
  // 記号実行フック
  virtual void onBranch(State&) {}
  virtual void onDeref(State&, Symbol&, Value&) {}
  virtual void onAlloc(State&, Symbol&, AllocInfo&) {}
  virtual void onFree(State&, Symbol&, FreeInfo&) {}
  virtual void onReturn(State&, Value&) {}
  virtual void onCall(State&, CallInfo&) {}
};

// 検出
struct Event { EventKind kind; SymbolId sym; Value val; SourcePos loc; };
struct Defect {
  CheckerId checker;
  std::vector<Event> events;      // 根拠パス
  IntegrityLevel integrity;
  Impact impact;
  std::vector<SourceRange> notes;
};
}
```

- plugin ABI: `kagami_plugin_v1` エントリーポイント + checker 登録。バージョン照合で非互換を拒否。

### 5.3 Rule の表現(3 種)

| 種 | 実装 | 例 |
|---|---|---|
| 自動判定 | RuleChecker(C++ or YAML) | MISRA C:2012 R11.4(void*→関数ポインタ) |
| 部分自動 | visitor + 補助情報(データフロー結果) | R11.6 の一部(キャスト前後の型検査) |
| 手動レビュー | レポートに「要確認」として列挙 | R1.3(実装定義挙動の文書化) |

---

### 5.4 Fix-it 基盤

- 各 checker はイベントとともに**修正候補**を出力できる:
  `Fix { edits: TextEdit[], confidence, description }`、`TextEdit = { range(SourcePos..SourcePos), replacement }`。複数 edit 同时適用可。
- **適用規則**: 曖昧さなし(AST レベル編集)の修正のみ。ヒューリスティック patch は禁止。
- **衝突検出**: 同一 TU 内の重複 edit を検出し、衝突分をスキップ+報告(first-wins ではなく安全側)。
- **適用パイプライン**: `kagami fix` → edit 収集 → 衝突解決 → 適用 →(任意)`--verify` 再パース → レポート更新。
- **出力**: in-place 適用 / unified patch / clang-tidy `--export-fixes` 互換 YAML。
- **SARIF**: `results[].fixes[]`(artifactChanges)で GitHub/IDE が消費。
- **既定**: MOD 系 fix 既定有効、STY 系 fix はオプトイン(`kagami fix --only`)。
- 詳細: `06-oss-parity.md` §5。

---

## 6. ⑥ Backend(永続化・レポート)

### 6.1 Defect DB スキーマ(SQLite、`PRAGMA user_version = 2`)

```
snapshot(id, project, created_at, capture_hash, toolchain, stats_json, fingerprint_scheme)
compilation_unit(id, snapshot_id, source_path, language, std, command, content_hash, diag_json)  -- PK(snapshot_id, id)
function(snapshot_id, id, cu_id, mangled_name, demangled_name, loc_start, loc_end, summary_blob)
issue(fingerprint, scheme, checker_id)                      -- 欠陥そのもの(snapshot をまたぐ)
defect(snapshot_id, id, fingerprint, checker_id, integrity, impact, state,
       first_snapshot_id, last_snapshot_id, occurrence_count, checker_name, function_name,
       definition_file, function_signature, sink_anchor, cwe, standards, function_id)  -- 出現。PK(snapshot_id, id)
defect_event(snapshot_id, defect_id, ordinal, seq, kind, symbol_ref, value_repr, condition_text, taken, file, line, col)
defect_location(snapshot_id, defect_id, role, file, line, col)  -- role: primary|note|suppressed_by
defect_note(snapshot_id, defect_id, ordinal, note)
rule(rule_id, pack_id, checker_id, standard, rule_no, kind, severity, taxonomy_json)
suppression(id, project_id, scope_json, checker_filter, reason, created_by, expires_at)
triage_log(id, defect_id, from_state, to_state, actor, comment, at)
baseline(id, project_id, snapshot_id, created_at, name)
metric(id, snapshot_id, scope_json, kind, value)
```

- 外部キーは有効。snapshot を削除すると、それを参照する行は連鎖削除される。出現がなくなった issue も削除し、他の snapshot の `first/last_snapshot_id` は自身の snapshot に置き換える。
- 1 回の解析の保存は 1 トランザクション。TU の診断は `compilation_unit.diag_json` に持つ。
- 版のない旧 DB は、開くときに 1 トランザクションで v2 へ移行する(旧 fingerprint は方式 1)。新しい版の DB は変更せずに拒否する。
- snapshot の比較は fingerprint の多重集合の差。方式の版が違う snapshot の比較はエラーにする。

### 6.2 Fingerprint(安定 ID、方式 2)

```
fingerprint = SHA-1( 長さ接頭辞つきの列:
                     方式の版, checker_id
                   , 定義ファイルのプロジェクト相対パス('/' 区切り)
                   , 関数の識別子(修飾名 + 型 + 引数型。位置に依存する部分は除く)
                   , 問題箇所のアンカー(操作の種類 + 正規化した式 + 対象の変数・フィールド)
                   , 原因イベント列(実行順のまま)
                   [, 出現順]   -- ここまでが同じ欠陥の 2 件目以降だけ
                   )
```

- 行・列・内部の採番(`heapN`/`resN`、CFG ブロック名)は含めない。ファイルの移動は値が変わるので、snapshot 間の対応付けで引き継ぐ。
- 原因イベントは driver が共通で選ぶ: 問題箇所の式に現れる変数(と同じオブジェクト)に関するイベントを、問題箇所まで。checker がアンカーを自分で設定した場合は、そのイベント列をそのまま使う。
- 全 TU の結果をまとめた後に 1 回だけ計算し(`assignFingerprints`)、JSON・SARIF・DB は同じ値を出す。`--jobs` に依存しない。
- 現状の制限: IR がクラスの外で定義したメンバ関数の所属クラスを持たないため、同じファイルの `A::f` と `B::f` が同じ内容なら出現順だけで区別する。

### 6.3 状態遷移

```
New ──triage──▶ Confirmed ──fix──▶ Fixed ──再出現──▶ Recurrent ──▶ Confirmed ...
 │                    │
 │                    ├──▶ False Positive ──▶ Suppressed(suppression 化)
 │                    └──▶ Deferred(期限付き)
 └──(suppression 一致)──▶ Suppressed
```

- 解析ごとの自動遷移: 前回存在→今回消失 = Fixed、出現 = Present/Recurrent。triage 操作は履歴に記録。

### 6.4 Snapshot Store

- `.kagami/store/<sha256-prefix>/...` のコンテンツアドレス領域。IR・要約・マニフェスト・DB を格納。
- snapshot は immutable。更新は新 snapshot として追加(旧 snapshot は GC/保持設定で整理)。

### 6.5 レポート生成

- **HTML**: 静的 1 フォルダ(`report/index.html` + assets)。Defect 詳細(根源パス、コードハイライト、状態操作)、Rule カバレッジ、メトリクス。
- **SARIF 2.1.0**: `run.tool.driver.rules[]`(taxonomy: CWE・標準ルール番号、tags)、`results[]`(`partialFingerprints`、`relatedLocations` で根拠パス、`security-severity`)。
- **JSON**: DB の完全エクスポート(ダッシュボード/API と同一スキーマ)。

---

## 7. ⑦ Orchestration・並列・増分

### 7.1 タスクパイプライン

```
[Capture] ─▶ [Parse Tasks] ─▶ [Mid-end Tasks] ─▶ [Analyze Tasks] ─▶ [Store/Report]
             (TU 単位)          (TU 単位+index)      (関数単位)
```

- 各段は独立ワーカープール(ワークスチーリング)。段間キューで バックプレッシャ。
- TU 内は関数単位で analyze を分割(大関数はサブタスク)。

### 7.2 メモリバジェット

- 全体バジェット既定 24 GB。ワーカー数 = min(cores, budget / 2 GB)。
- checker ごとに per-function メモリ上限(既定 256 MB)と時間上限(既定 10 秒)を設定可能。超過時は部分結果。

### 7.3 増分解析

1. 前 snapshot の TU content_hash と比較 → dirty TU 集合。
2. dirty TU の依存(インクルード関係・呼び出し・要約参照)を後方追跡 → 再解析セット。
3. 再解析 TU の要約のみ再計算(他 TU の要約は流用)。
4. 結果は fingerprint 突合で状態更新(新規/消失/不変)。

### 7.4 決定性

- 解析順・ハッシュ・fingerprint・レポート ID すべてを决定論的に(並列順序に依存しない集約、安定ソート)。

---

### 7.5 Check Level(予算プロファイル)

cppcheck `--check-level` 風のプロファイル。エンジン予算を一括制御する:

| Level | 記号実行 | データフロー/値解析 | 関数間 | テイント深度 | 用途 |
|---|---|---|---|---|---|
| `fast` | off(lint+1 パス) | reaching/live のみ | off | off | pre-commit、大規模 smoke |
| `normal`(既定) | 経路 100k | + 定数/範囲/NULL | on(要約) | 8 | CI、PR gate |
| `exhaustive` | 経路 1M+、反復増 | 深い valueflow | on + 深掘り | 16 | リリース監査、深スキャン |

- `--check-level` / 設定 `analysis.checkLevel`。checker 単位の上書き可。

### 7.6 Diff-aware 解析

- `--diff-aware <git-ref>`: **イベント位置**が diff hunk 内の defect のみ報告(行レベル filter)。
- `--diff-aware-func`: diff で触れた**関数内**の全 defect を報告(関数レベル)。
- baseline 比較(snapshot 単位)と補完。PR gate 向けで、clang-tidy-diff.py 相当を内蔵提供。

### 7.7 階層設定と path/header フィルタ

- **階層設定**: 各ディレクトリに `.kagami.yaml` を置き nearest-first で合成。マージ規則: checkers = 除外/追加マージ、style = 置換、analysis = 継承。
- **pathFilters**: glob 単位で checker 除外(例: `src/legacy/**` で `KGM-STY-*`/`KGM-MOD-*` 除外)。
- **headerFilter**: 触发 TU が regex に一致する場合のみヘッダ内 defect を報告(clang-tidy HeaderFilterRegex 相当)。既定: プロジェクトスコープの全ヘッダ。

---

## 8. 保存レイアウト

```
<project>/
 └── .kagami/
      ├── kagami.yaml              # project 設定(04-interfaces §3)
      ├── suppressions.yaml        # suppression 定義
      ├── baselines/               # baseline メタデータ
      ├── store/                   # コンテンツアドレスストア
      │    └── <sha256…>/…
      ├── snapshots/
      │    └── <snapshot-id>/
      │         ├── manifest.json      # capture 記録
      │         ├── db.sqlite          # snapshot DB
      │         ├── ir/                # TU-IR(圧縮)
      │         ├── summaries/         # 関数要約
      │         └── stats.json         # 解析メタデータ
      └── reports/
           └── <report-id>/index.html
```

---

## 9. 技術スタック・依存

| 領域 | 採用 | 備考 |
|---|---|---|
| 言語 | C++20 | MSVC / Clang / GCC でビルド |
| ビルド | CMake ≥ 3.26 + ccache 想定 | Windows/Linux |
| Frontend | LLVM/Clang(静的/共有ライブラリ) | 単一バージョンピン(19.x 起点)。アップグレードは lowering 回帰テストで担保 |
| DB | SQLite(埋め込み) | WAL モード、snapshot ごと 1 ファイル+共有 store |
| JSON | header-only(nlohmann/json 等) | |
| CLI 引数 | header-only(CLI11 等) | |
| HTTP/REST | header-only(httplib 等)+ 静的 SPA | dashboard 用 |
| テスト | GoogleTest + 内部コーパス + libFuzzer(capture/解析) | |
| スクリプト(P4) | Lua 埋め込み | スクリプトルール(cppcheck addon 相当) |

---

## 10. 主要な設計決定(ADR サマリ)

| # | 決定 | 理由 | 却下案 |
|---|---|---|---|
| D1 | Frontend = libclang 埋め込み + 自作ミドルエンド | 構文/意味の再発明を回避し、深さ(解析)に投資できる。Clang 非成立コードも error recovery で部分解析 | 完全自作パーサ(作業量过大)/ Clang SA 直接拡張(上限が低い) |
| D2 | Checker 層を自前 IR に lowering | Clang API 変更の影響隔離、checker SDK の安定化 | Clang AST 直接(依存が深い) |
| D3 | DB = SQLite | 展開容易・単一ファイル・snapshot 単位で管理可能 | 独自 Format / Postgres(SaaS 用) |
| D4 | fingerprint に位置を含めない | 行ズレへの頑健さ、Coverity 的同一下 | 完全位置ハッシュ |
| D5 | TU 並列 + 段別パイプライン | 大規模での線形拡張、メモリ制御 | プロセス分割(初速は processes だが状態共有が難) |
| D6 | 要約の永続化 | 増分解析と関数間解析の両方の速度基盤 | 毎回再計算 |
| D7 | C++20(ツール本体) | Clang 連携・性能 | Rust(FFI 層) |
| D8 | Style エンジン = Token+AST+CFG の 3 層 | cppcheck 級速度(データフロー不要)と clang-tidy 級の深さを両立 | 全部データフロー(遅い)/Token のみ(浅い) |
| D9 | Fix-it = 宣言的テキスト編集+衝突検出 | 安全適用、SARIF/IDE 消費、外部ツール不要 | regex patch(壊れやすい)/libTooling 的リファクタ(重い) |
| D10 | Library Model = YAML + cppcheck `.cfg` import | 組み込みの版管理、ユーザー拡張、cppcheck からの移行 | `.cfg` のみ(表現力不足)/ハードコード(不透明) |
| D11 | diff-aware を内蔵(外部スクリプトではない) | 単一バイナリ、DB/triage/gate と統合 | clang-tidy-diff.py 風外部スクリプト |