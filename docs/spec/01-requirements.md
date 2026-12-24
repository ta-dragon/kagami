# 鏡 (KAGAMI) 仕様書 — 01. 要件定義

要件は機能要件(FR-*)と非機能要件(NFR-*)で構成する。各要件は検証基準(AC: Acceptance Criteria)を伴う。Phase 番号は `05-roadmap.md` のロードマップに対応。

凡例: `[P0]` Phase 0(基盤) ` [P1]` Phase 1(MVP) `[P2]` Phase 2 `[P3]` Phase 3 `[P4]` Phase 4

---

## 1. 機能要件 — FR-CAP: Capture / Frontend

### FR-CAP-001 ビルド傍受 `[P1]`

`kagami build -- <ビルドコマンド>` でビルドをラップし、以下を記録する。

1. 全コンパイル単位の完全コマンドライン(コンパイラ、オプション、インクルードパス、定義)
2. 生成されたオブジェクト/ソースの対応( TU ごとの出力)
3. 解析対象 TU の選別(ビルド対象のみ。テストコード・コードジェネレータは除外可能)

- **AC**: CMake+Ninja、Make、MSBuild、Bazel の各サンプルプロジェクトで、ビルド 1 回のラップから全 TU の記録が得られる。
- **実装**: コンパイララッパ(`kagami-cl` 等)を PATH 先頭に差し込む、またはビルドツールのネイティブフック(compile_commands.json 生成)を使う。

### FR-CAP-002 直接取り込み `[P1]`

ビルドを走めなくても取り込める:

- `compile_commands.json`(CMake `CMAKE_EXPORT_COMPILE_COMMANDS`、Bear 相当)を直接読む
- 指定パス以下の `.c/.cpp/.h/.hpp` を走査して単独 TU として解析(フォールバックモード。ヘッダのみでも解析可能)

- **AC**: `compile_commands.json` のみ与えた場合、`kagami analyze` が完走し結果が得られる。

### FR-CAP-003 ツールチェーン対応 `[P1]`

| ツールチェーン | 標準 | Phase |
|---|---|---|
| Clang/LLVM (x64, arm64) | C99–C23, C++11–C++23 | P1 |
| GCC (MinGW / Linux) | 同上(主要サブセット) | P1 |
| MSVC (cl.exe) | C11/C++17–C++23 | P2(Windows ファースト) |

- マクロ(`#define` 関数型マクロ含む)、プリコンパイルヘッダ、`__FILE__/__LINE__`、ネイティブビルド/クロスビルドの区別を保持する。
- **AC**: 同一ソースを Clang/GCC で取り込み、TU 解析結果の差異レポート(diagnostics 単位)を出せる。

### FR-CAP-004 堅牢性:不完全なコードでも解析する `[P1]`

- 解析不能な TU(ヘッダ解決失敗、ビルドエラー)でも、**部分 AST で解析を継続**する(Coverity 方式の error recovery)。
- 未解決シンボルは「未解決记号」として IR に載せ、影響範囲(呼び出し元・型)を推定して解析を打ち切らない。
- 1 TU の失敗で全体スナップショットを失敗扱いにしない(失敗 TU レポートを保存)。

- **AC**: 意図的に 3 種の壊れた TU を含むプロジェクトで、完走し、壊れた TU に診断が付き、他 TU の defect が出続ける。

### FR-CAP-005 ヘッダ/インクルードの扱い `[P1]`

- システムヘッダとプロジェクトヘッダを区別し、解析対象(TU の所有ファイル)を定義する。
- インクルードガード/`#pragma once`/重复 include を処理し、同一 TU 内での再解析を回避。
- マクロで守られた分岐コード(`#ifdef DEBUG` 等)は全展開候補として記録し、実効構成は capture 時定義で確定。

### FR-CAP-006 生成コード対応 `[P2]`

- ビルド中に生成されたファイル(コードジェネレータ、flex/bison、MOOSE 的ジェネレータ)を TU として認識・記録する。
- 生成ファイルの除外/包含を project 設定で制御。

---

## 2. 機能要件 — FR-MID: ミドルエンド

### FR-MID-001 中間表現(IR) `[P1]`

- AST を正規化した **TU-IR**(式・文・型・宣言・初期化子)を持つ。Clang AST/Sema を直接扱うのではなく、自前 IR へ lowering することで、checker 側を Clang バージョンから独立させる。
- 型システム: 基本型、配列、ポインタ(多次元)、関数型、構造体/共用体/列挙、テンプレートインスタンス(具体化後)、型名修飾(C++ ABI 準拠の修飾名)。

- **AC**: 同一コードを Clang 17/18/19 で取り込み、IR の比較テストが通る(低減層の回帰テスト)。

### FR-MID-002 記号表とグローバルインデックス `[P1]`

- TU 単位の記号表(スコープ、名前解決、ODR 解決)と、プロジェクト単位の**グローバルインデックス**(関数/変数/型の定義所在、弱シンボル、テンプレート、inline)を持つ。
- cross-TU 参照(extern、静的ライブラリ境界)をリンクグラフとして解決する。

### FR-MID-003 CFG 構築 `[P1]`

- 全関数について**構造化 CFG**(領域/exception edge 含む)を構築。
- `switch`/`goto`/三項/短絡評価/例外(C++ throw/catch)/RAII cleanup path/longjmp の分岐を正しく表現。
- `noreturn` 関数、終了処理(exit、abort、例外)を制御フロー終了として扱う。

### FR-MID-004 SSA `[P1]`

- CFG 上のデータフロー解析用に SSA 形式(φ ノード)を構築。定数伝播・到達定義・live 変数・値域解析の基盤とする。

### FR-MID-005 呼び出しグラフ `[P2]`

- 静的呼び出しグラフ(直接呼び出し + 関数ポインタ)を構築。
- points-to 解析(VTA ライト級)により関数ポインタの候補集合を推定し、CALLGRAPH を構成する。
- 再帰・相互再帰を許可し、解析時に循環を安全に処理(要約の固定点反復)。

### FR-MID-006 関数要約(Interprocedural Summary) `[P2]`

- 各関数について、入出力効果(返り値の NULL 性、引数の所有権・境界、テイントの伝搬、解放の有無、例外の送出/伝播)を要約として保存・再利用する。
- 要約は snapshot 内に保存し、増分解析・再解析で再利用する。

---

## 3. 機能要件 — FR-ENG: 解析エンジン

### FR-ENG-001 パスセンシティブ記号実行 `[P1]`

- 関数内を**パスセンシティブに**追跡する記号実行エンジン。
- 状態: 変数の値(NULL/非 NULL、定数、値域、所有権、テイント)、分岐条件の解、パス履歴。
- 分岐爆発対策: 経路数上限(デフォルト 100,000)、深さ上限、状態のマージ(同じ条件式で合流したら統合)、反復制限。各上限は設定可能。
- 検出は**イベント列**(代入→分岐→参照…)として記録し、integrity level を算出する。

### FR-ENG-002 データフロー解析フレームワーク `[P1]`

- 固定点反復の共通フレームワーク(reaching definitions、live variables、use-def チェーン)。
- 値解析: 定数伝播、区間解析(整数値域)、符号/符号なし、NULL 性の propagation。
- 未初期化解析(def-use からの未初期化読み出し検出)。

### FR-ENG-003 メモリモデル `[P1]`

- 生成/解放の追跡: `malloc/free`、`new/delete`、`new[]/delete[]`、 realloc、`calloc`、C++ コンテナ(`std::vector` 等の所有権)、スマートポインタ(`unique_ptr/shared_ptr/weak_ptr`)、RAII。
- 所有権モデル: owner/borrower の推定、移動セマンティクスの追跡。
- リーク検出(関数内 + 出口時)、二重解放、解放後使用、サイズ不一致(`new[N]`/`delete` 等)。

### FR-ENG-004 テイントエンジン `[P2]`

- source/sink/sanitizer の 3 層モデル:
  - **source**: 引数(呼び出し側の未検証値)、`getenv`、`read/recv`、`scanf` 系、ファイル読み込み、ネットワーク、ユーザー入力の典型 API
  - **sink**: `strcpy/sprintf/system/exec/popen/fopen/eval` 系、SQL 文字列生成、パス操作
  - **sanitizer**: 検証・エスケープ・範囲制限(値域検証、許可リスト、`strlcpy` 等)
- 宣言的モデル(YAML)で source/sink/sanitizer を定義でき、C++ plugin で拡張可能。
- 関数間テイント伝搬(要約経由)。

### FR-ENG-005 値域・オーバーフロー解析 `[P1]`

- 整数の値域を区間で追跡し、演算・代入・シフト・キャストでのオーバーフロー/切り詰め/符号拡張問題を検出。
- ゼロ除算(定数・変数・除算前条件)。

### FR-ENG-006 並行解析(Concurrency) `[P3]`

- ロック取得/解放の CFG 走査(同一関数内 + 呼び出し経由)。
- グローバル/静的変数のデータ競合(ロックなし同時アクセス)の候補検出。
- `atomic`/`thread` ライブラリのモデル化( libstdc++/libc++/pthread/Win32 API)。

### FR-ENG-007 决定性 `[P1]`

- 同一入力 + 同一設定 + 同一スレッド数で、**同一の snapshot が再現**されること(解析順序・ハッシュ・ID 生成の决定化)。
- **AC**: 10 回実行で snapshot ハッシュが完全一致。

---

## 4. 機能要件 — FR-CHK: チェッカー・ルール

### FR-CHK-001 Defect Checker `[P1]`

`03-checkers.md` §2 のカタログ(P1 欄)を実装する。各 checker は:

- 安定 ID(例: `KGM-NUL-001 FORWARD_NULL`)
- 分類(カテゴリ、CWE、対応する標準ルール)
- integrity level の算出ロジック
- イベント列の出力
- デフォルト有効/無効

### FR-CHK-002 Rule Checker(標準準拠) `[P2]`

- Rule Pack: MISRA C:2012、CERT C(自動判定サブセット)を P2 で提供。
- P3: MISRA C++:2023、AUTOSAR C++14、MISRA C:2023 対応、CWE Top 25 完全マッピング。
- 各ルール: 自動判定 / 部分自動(補助情報)/ 手動レビュー の 3 種を分類し、レポートで明示。
- Deviation 記録(根拠テキスト、承認者、有効期限)をレポート・DB に含める。

### FR-CHK-003 カスタムルール `[P2]`

- **宣言的ルール(YAML)**: AST/CFG パターンマッチ + 述語(式・型・値・位置条件)。コード記述なしでルール追加可能。
- **C++ plugin SDK**: checker ライブラリを動的ロード(または静的リンク)。Context/Event/Visitor API を公開。
- Rule Pack への追加、severity/impact の上書き、除外指定。

- **AC**: YAML -only で「`memcpy` の第 3 引数が定数でなく size_of(宛先)より大きい」ルールが書け、defect が出る。

### FR-CHK-004 メトリクス `[P2]`

- 循環的複雑度(CC)、NPATH、Halstead、保守性指数、コメント率、fan-in/fan-out、継承深さ、LOC/SLOC、依存関係(インクルード/呼び出し)。
- ファイル/関数/プロジェクト単位で集計、リスク上位 N の抽出。

### FR-CHK-005 チェッカーの構成 `[P1]`

- 設定での有効/無効、impact/severity 上書き、integrity 下限(これ未満の検出を報告しない)、対象ファイル/拡張子のフィルタ。
- 実行時 `--only` / `--exclude`。

---

## 5. 機能要件 — FR-DB: 欠陥管理

### FR-DB-001 欠陥 DB `[P1]`

- SQLite バックエンド。snapshot ごとに TU・関数・defect・event・rule メタデータを保存。
- Defect の安定 ID: `hash(checker, 正規化イベント列, 記号パス)` により、コード微修正後も同一視(位置のズレに頑健な fingerprint)。
- **AC**: 1 行挿入/削除を挟んでも同一 defect が同一 ID で追える(fingerprint の回帰テスト)。

### FR-DB-002 Snapshot 管理 `[P1]`

- `kagami snapshot list|show|delete|export`。スナップショットは不変(immutable)で、解析ごとに新增。
- 保存形式: 内容ハッシュ(コンテンツアドレス)で重複排除、エクスポートは JSON/バンドル。

### FR-DB-003 差分・増分解析 `[P1]`

- **増分解析**: 前 snapshot との TU コンテンツハッシュ比較で dirty TU のみ再解析。影響 TU(依存)を再計算して cross-TU 要約を無効化。
- **差分レポート**: baseline からの新規/消滅/状態変化の defect 一覧。
- **AC**: 100 万行プロジェクトで単一ファイル変更後の増分解析が ≤ 60 秒。

### FR-DB-004 状態管理(triage) `[P1]`

- 状態: New / Confirmed / False Positive / Fixed / Deferred / Suppressed / Recurrent。
- 変更履歴(誰が・いつ・なぜ)を保存。CLI とダッシュボードから操作。
- 再出現検出(固定→再発で Recurrent)。

### FR-DB-005 Suppression `[P1]`

- 粒度: プロジェクト / ファイル / 関数 / 行範囲 / チェッカー ID / 表現式(正規表現)/ fingerprint。
- 理由(reason)と有効期限を必須フィールド化(期限切れは失効)。
- 設定ファイル(`.kagami/suppressions.yaml`)とコメントインライン(`// kagami: suppress reason="..."`)の両対応。

### FR-DB-006 Baseline `[P2]`

- `kagami baseline create` で基準スナップショット指定。gate/レポートは baseline 差分のみ評価。
- Baseline からの drift(追加/解決)の追跡。

---

## 6. 機能要件 — FR-RPT: レポート・ダッシュボード

### FR-RPT-001 レポート形式 `[P1]`

| 形式 | 内容 | Phase |
|---|---|---|
| HTML | 自己完結 1 フォルダ(ソースハイライト、根拠パス、フィルタ) | P1 |
| JSON | 全データ(API/レポート用) | P1 |
| SARIF 2.1.0 | GitHub Code Scanning / CI 統合 | P1 |
| CSV / JUnit XML | エクスポート・CI アーティファクト | P2 |

### FR-RPT-002 Web ダッシュボード `[P1]`

`kagami serve` で起動するローカル Web UI:

- **Overview**: defect 数(影響別)、新規/解決トレンド、top リスクファイル、ルールカバー率
- **Defects**: フィルタ(影響、integrity、状態、チェッカー、標準、ファイル)、根源パス表示、トリアージ操作
- **Rules**: ルール一覧・ Pack 別進捗・deviation 一覧
- **Snapshots**: 一覧・比較・trend
- **Metrics**: メトリクスヒートマップ、複雑度分布

- REST API(§04 参照)で UI と CLI を同じデータ層に接続。
- **AC**: CLI の triage 操作がダッシュボードに即反映され、逆もしかり。

### FR-RPT-003 監査レポート `[P3]`

- 標準準拠レポート( Pack 別の自動/手動/ deviatio内訳、deviation 証跡、承認者)。
- 関数安全認証(TÜV/Qualification Kit)向けのツール証明資料(既知の制限・検証手順)を生成。

---

## 7. 機能要件 — FR-CI: CI 統合・Quality Gate

### FR-CI-001 Quality Gate `[P2]`

ポリシー定義(設定ファイル):

- 条件例: 「新規 defect の impact=High が 0 件」「integrity ≥ 3 の新規 defect が 0 件」「特定ルールの準拠率 ≥ 95%」
- gate 失敗で終了コード非 0。PR 用の差分モード(baseline 比較)。

### FR-CI-002 CI レシピ `[P2]`

- GitHub Actions(公式アクション)、Jenkins(パイプラインスニペット)、Azure DevOps、GitLab CI。
- SARIF アップロード(GitHub Code Scanning)のレシピ。

### FR-CI-003 終了コード `[P1]`

| コード | 意味 |
|---|---|
| 0 | 成功(gate 通過、または gate なし) |
| 1 | 解析は成功したが gate 失敗 |
| 2 | 解析エラー(TU 失敗込み) |
| 3 | 使用方法/設定エラー |

---

## 8. 機能要件 — FR-IDE / FR-EXT: 拡張

### FR-IDE-001 VS Code 拡張 `[P3]`

- compile_commands.json 連携でエディタ内リアルタイム解析、problem matcher 表示、quick fix 候補。
- LSP 準拠(他エディタからも利用可能にする)。

### FR-EXT-001 Checker SDK 公開 `[P2]`

- checker/ルール開発の SDK(ヘッダ + サンプル + ドキュメント)。
- 動的ロード(OS: DLL/.so)と静的リンクの両対応。
- plugin ABI のバージョン管理(checker API 互換性)。

---

## 9. 機能要件 — OSS Parity(FR-STY / FR-FIX / FR-PFC / FR-CFGH / FR-LIB / FR-DIFA / FR-GRP / FR-SCRIPT)

clang-tidy / cppcheck 同等機能の要件。機能の詳細・マッピングは `06-oss-parity.md` を正とする。

### FR-STY-001 スタイル/保守性チェッカー `[P1]`

- 未使用検出: 変数/パラメータ/構造体メンバ/インクルード/typedef。**未使用関数は全体到達性**(エントリポイント・export・vtable から到達しないもの)で判定。
- 冗長: redundantAssignment、redundantCode、duplicateBranch、duplicateExpression、unknownEvaluationOrder、redundantBreak。
- 簡略化・変換: uselessComparison、implicitIntConversion、float→double 引数 promotion、初期化時 narrowing。
- constness・シャドー: 引数 const 欠落、メンバ const 適格、変数シャドー、operator shadow。
- インクルード衛生: missingInclude / missingIncludeSystem、インクルードガード欠落。
- Enable groups(`--enable style,unusedFunction,missingInclude,...`)で一括制御。
- **AC**: ≥ 20 style checker が動作。スタイルパス単体がフル解析の ≥ 5 倍速度。未使用関数検出が scan モード(ビルド非依存)でも動作。

### FR-STY-002 命名規則 `[P2]`

- 設定駆動(style keyword または regex): functions / types / members / parameters / variables / macros / enums / namespaces 分别。
- 違反は KGM-STY-017 として報告、`naming` group で単独有効化。
- **AC**: 同一コードベースで snake_case / camelCase / 接頭辞の 3 設定を切り替えて検出できる。

### FR-STY-003 マジックナンバー `[P2]`

- 許可リスト(0/1/-1 等)+ ファイル/ディレクトリ単位のオーバーライド設定。

### FR-FIX-001 Fix-it 生成 `[P2]`

- fix 可能 checker が defect とともに修正候補 `Fix{edits, confidence, description}` を出力。
- MOD 系は既定有効、STY 系はオプトイン。
- 出力: SARIF `results[].fixes[]`、clang-tidy `--export-fixes` 互換 YAML。
- **AC**: ≥ 15 の fix 可能 MOD checker。export 形式が文書化され往復できる。

### FR-FIX-002 Fix 適用 `[P2]`

- `kagami fix`: `--dry-run`(preview)/ `--out`(in-place 適用 or patch 出力)/ `--only <checker>` / `--verify`(適用後再パース)。
- 衝突検出: 同一 TU 内での重複 edit はスキップ+報告。
- **AC**: Parity コーパスで fix 成功率 ≥ 95%(適用後・対象 defect が消え、新規 High/Medium defect を増やさない)。

### FR-PFC-001 パフォーマンスチェック `[P3]`

- KGM-PRF-* 群: move-const-arg、inefficient-string-concatenation、type-promotion-in-math-fn、no-automatic-move、unnecessary-value-param、faster-string-find、enum-size ほか(§06 §6)。

### FR-CFGH-001 階層設定・path/header フィルタ `[P2]`/`[P3]`

- 各ディレクトリの `.kagami.yaml`(nearest-first マージ: checkers=マージ、style=置換、analysis=継承)`[P2]`。
- `pathFilters`: glob 単位で checker 除外 `[P2]`。
- `headerFilter`: 触发 TU 一致 regex でヘッダ報告を filter `[P3]`。

### FR-LIB-001 Library 挙動モデル `[P2]`/`[P3]`

- YAML モデル: format strings(printf 系)、メモリ(確保/解放/所有権/サイズ引数)、規約(NULL/errno/pure/alias)、taint 役割(source/sink/sanitizer)。
- 組み込み: libc、libstdc++/libc++、win32、pthread、よくある OSS(curl、sqlite3、zlib、openssl サブセット)`[P2]`。
- cppcheck `.cfg` import(`kagami libs import`)+ Platform Profile(win32/win64/unix64/arm64 等の型幅・API)[`P3`]。
- **AC**: strcpy(sink)/getenv(source)/malloc(allocates)のモデルがテイント検出とリーク検出に影響する。

### FR-DIFA-001 Diff-aware 解析 `[P2]`

- `--diff-aware <git-ref>`: イベント位置が diff hunk 内の defect のみ報告。
- `--diff-aware-func`: diff で触れた関数内の全 defect を報告。

### FR-GRP-001 Enable Groups・Warnings-as-Errors `[P1]`/`[P2]`

- groups: all / warning / style / readability / naming / modernize / performance / portability / unusedFunction / missingInclude / security / concurrency / misra / cert `[P1]`。
- `warningsAsErrors`(glob): error 化した checker の新規検出を gate 失敗に反映 `[P2]`。

### FR-SCRIPT-001 スクリプトルール(Lua) `[P4]`

- Lua 埋め込み visitor API(IR/CFG/トークン)+ カスタム suppression 登録。cppcheck addon 相当を同一プロセス・同一 DB 上で動作。

---

## 10. 非機能要件 — NFR

### NFR-PERF 性能 `[P1]`

| 指標 | 目标 |
|---|---|
| フル解析スループット | ≥ 65,000 LOC/分/コア(100 万行・16 コア ≤ 15 分) |
| lint ルールのみ(記号実行なし) | ≥ 3 倍速 |
| 増分解析(単一ファイル変更、100 万行) | ≤ 60 秒 |
| ピークメモリ | ワーカーあたり ≤ 2 GB、全体 ≤ 24 GB(16 コア) |
| スタイルパス速度 | スタイルのみ(記号実行なし)≥ フル解析の 5 倍 |
| Fix 適用 | ≤ スタイルパスの 2 倍(衝突検出+任意 verify 含む) |

- 並列化: TU 単位のタスクパイプライン + ワークスチーリング。メモリバジェット超過でワーカー削減。

### NFR-SCALE 大規模 `[P2]`

- 1,000 万行 / 5,000 TU / 100 ライブラリ境界の monorepo で完走。
- ディスク使用: snapshot あたりソース容量の ≤ 1.5 倍(コンテンツアドレス重複排除)。

### NFR-PREC 精度 `[P1]`

- 内部既知バグコーパス(≥ 1,200 件)で:
  - P1 チェッカー対象の検出率 ≥ 85%
  - FP 率 ≤ 15%(影響別: High ≤ 10%、Medium ≤ 20%)
- コーパスは回帰テストとして CI 化(ベンチマークスイート)。

### NFR-REL 堅牢性 `[P1]`

- 解析対象コードのバグ・不完全さで**クラッシュしない**(fuzz: libFuzzer で capture/解析器を継続 fuzz)。
- 1 TU の失敗は TU レポートに記録して続行。
- タイムアウト/メモリ超過は checker 単位で打ち切り、部分結果を報告。

### NFR-PORT 移植性 `[P1]`

- Windows 10/11 (x64)、Linux (x86_64, aarch64)。
- ビルド: CMake ≥ 3.26、C++20。依存: LLVM/Clang(ライブラリ)、SQLite。他は header-only 優先。

### NFR-OBS 可観測性 `[P1]`

- `--verbose` で段階ログ(capture/parse/analyze の所要、TU 数、メモリ)。
- 解析メタデータ(TU 数、checker 実行時間、イベント数、上限到達状況)を snapshot に保存し `kagami snapshot show` で確認。

### NFR-DOC 文書化 `[P2]`

- Checker ごとの説明(検出内容・例・FP パターン・回避策)。`kagami rules show <ID>` で CLI から閲覧。
- ユーザーガイド(導入・設定・CI・レポート)。

---

## 11. 要件トレーサビリティ

| 要件群 | 仕様箇所 |
|---|---|
| FR-CAP-* | 02-architecture §1–2 |
| FR-MID-* | 02-architecture §3 |
| FR-ENG-* | 02-architecture §4、03-checkers §2–3 |
| FR-CHK-* | 03-checkers 全体 |
| FR-STY/FR-FIX/FR-PFC/FR-CFGH/FR-LIB/FR-DIFA/FR-GRP/FR-SCRIPT | 06-oss-parity 全体、02-architecture §3.7/§4.4/§5.4/§7.5–7.7、03-checkers §5–9 |
| FR-DB-* | 02-architecture §5–6、04-interfaces §2–5 |
| FR-RPT-* | 04-interfaces §6–7 |
| FR-CI-* | 04-interfaces §8 |
| NFR-* | 02-architecture §7–8、05-roadmap §4 |