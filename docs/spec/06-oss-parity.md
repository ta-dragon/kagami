# 鏡 (KAGAMI) 仕様書 — 06. OSS Parity(clang-tidy / cppcheck 同等機能)

clang-tidy と cppcheck が持つ機能を KAGAMI へ統合する。3 つのツール(Parasoft/Coverity 級の欠陥検出、clang-tidy/cppcheck 級のスタイル・修正支援)を**単一のエンジン・DB・レポート**で提供するのが目的。

---

## 1. 目的と位置づけ

| ツール | 本質 | KAGAMI での扱い |
|---|---|---|
| clang-tidy | スタイル/モダナイズ/bugprone/performance のチェック群 + **自動修正(fix-it)** + 設定エコシステム | STY/MOD/PRF/CG カタログ + Fix-it 基盤 + 階層設定 |
| cppcheck | ビルド非依存の軽量解析 + スタイル/未使用 + 値解析レベル + suppression + **ライブラリ挙動モデル(.cfg)** + addon | Scan モード強化 + STY/未使用 + Check Level + suppression(既存)+ Library Model + スクリプトルール |

KAGAMI が単一ツールで統合する価値:

1. **単一 DB/レポート**: スタイル違反と深い欠陥が同じ defect レコード・同じ fingerprint・同じ triage 状態を持つ
2. **Fix-it が defect と一体**: `kagami fix` がチェック優先度・suppression・gate と整合して動く(external スクリプト不要)
3. **設定の単一化**: `.clang-tidy` + cppcheck suppress + project 設定が 1 つの `kagami.yaml` 階層に統合
4. **速度**: cppcheck 級のスタイルパス(記号実行なし)と Coverity 級のフル解析を同じバイナリで level 切り替え

---

## 2. clang-tidy 機能マッピング

| clang-tidy 機能 | 内容 | KAGAMI 対応 | Phase |
|---|---|---|---|
| Check families | bugprone / cert / concurrency / cppcoreguidelines / hicpp / linux-kernel / llvm / misc / modernize / performance / portability / posix / readability / alpha.* | §3–§8 の STY/MOD/PRF/CG/PRT カタログ + 既存 defect catalog(§03) | P1–P3 |
| `.clang-tidy` 設定 | Checks(glob)、CheckOptions、FormatStyle | 階層 `.kagami.yaml` + checker options(§04) | P2 |
| 階層設定(per-directory) | 各ディレクトリの `.clang-tidy` が nearest-first で有効 | 各ディレクトリの `.kagami.yaml`(§11) | P2 |
| HeaderFilterRegex | ヘッダの報告対象-filter | `report.headerFilter`(§11) | P3 |
| `-fix` / `-fix-errors` | 診断の自動修正適用 | `kagami fix`(§6) | P2 |
| `--export-fixes` | 修正を YAML へ書き出し | `kagami fix --export-fixes`(§6) | P2 |
| clang-tidy-diff.py | git diff 行のみ報告 | `--diff-aware <ref>`(§10) | P2 |
| WarningsAsErrors | 特定 warning を error 化 | `warningsAsErrors` 設定 + gate(§12) | P2 |
| `-checks` glob | 有効/無効フィルタ | enable groups + pathFilters(§12) | P1 |
| Clang Static Analyzer 統合 | `clang-analyzer-*` 系 | 記号実行エンジンが中核(既存) | P1 |

---

## 3. cppcheck 機能マッピング

| cppcheck 機能 | 内容 | KAGAMI 対応 | Phase |
|---|---|---|---|
| `--enable=style/warning/...` | 有効グループ | enable groups(§12) | P1 |
| `--enable=unusedFunction` | 未使用関数検出(全体到達性) | KGM-STY-003(§5) | P1 |
| `--check-level=normal/exhaustive` | 解析深度レベル | Check Level: fast/normal/exhaustive(§9) | P2 |
| `--suppress=<file>` / inline suppress | 抑止ファイル・コメント | suppressions.yaml + inline(既存、begin/end 追加 §04) | P1 |
| `.cfg` ライブラリ定義 | 関数挙動(format/memory/taint/alias) | Library Model: YAML + `.cfg` import(§8) | P2/P3 |
| `--platform=...` | プラットフォーム定義(型幅等) | Platform Profile(§8) | P3 |
| `--project` / `--incremental` / `-j` | プロジェクト/増分/並列 | capture/増分/並列(既存) | P1 |
| `--json` / `--xml` | 出力形式 | JSON/SARIF/HTML レポート(既存) | P1 |
| build 非依存解析 | コンパイル情報なしでも解析 | scan モード + フォールバック解析(FR-CAP-002/004) | P1 |
| missingInclude / missingIncludeSystem | インクルード欠落検出 | KGM-STY-018/019(§5) | P1/P3 |
| Addon(Python) | スクリプト拡張(misra、threadsafety 等) | Plugin SDK(既存)+ Lua スクリプトルール(§13) | P4 |
| Premium(MISRA 完全/リーク) | 商用拡張 | MISRA Pack + メモリモデル(既存) | P2–P3 |
| valueFlow(値伝播) | 定数/範囲/ガード推論 | 値域/データフローエンジン(既存) | P1 |
| style 系(自動/operatorShadows/duplicateBranch 等) | スタイル・冗長チェック | STY カタログ(§5) | P1–P2 |

---

## 4. スタイル/Lint エンジン(新設)

### 4.1 3 層 visitor

| 層 | 入力 | 得意なチェック | 速度 |
|---|---|---|---|
| Token | ソーストークン列 | 命名規則、マジックナンバー、インクルード衛生、インデント(任意) | 最速 |
| AST | TU-IR | 未使用、冗長、型変換、モダナイズ、簡略化 | 速 |
| CFG/データフロー | CFG+SSA+要約 | duplicateBranch、unknownEvaluationOrder、constness、一部ルール | 中 |

- スタイルパス単体(記号実行なし)はフル解析の **≥ 5 倍** 速(NFR-PERF)。
- cppcheck 的 light 解析(scan モード)でも Token/AST 層は動作(CFG 層は build 情報次第で低下)。

### 4.2 チェッカー(代表サブセット)

ID refix: `KGM-STY-*`。詳細は §03-checkers §5。

| 区分 | 例 |
|---|---|
| unused | 変数/パラメータ/構造体メンバ/関数(全体到達性)/インクルード/typedef |
| 冗長 | redundantAssignment、redundantCode、duplicateBranch、duplicateExpression、unknownEvaluationOrder、redundantBreak |
| 簡略化 | uselessComparison、自乗/自乗根、bool 演算子の過剰 |
| 変換 | implicitIntConversion、float→double 引数_promotion、初期化時の narrowing |
| constness | 引数 const 欠落、メンバ const 適格 |
| シャドー | 変数シャドー、operator shadow、パラメータ/メンバ衝突 |
| 命名 | identifierNaming(設定駆動) |
| マジックナンバー | magicNumber(許可リスト設定) |
| インクルード | missingInclude / missingIncludeSystem、インクルードガード欠落 |

### 4.3 命名規則設定

```yaml
# kagami.yaml
style:
  naming:
    enabled: true
    functions: snake_case          # snake_case | camelCase | PascalCase | regex
    types: { prefix: "", suffix: "_t|_T" }   # 例: 型サフィックス
    members: "m_[A-Za-z0-9]*"      # regex も可
    parameters: snake_case
    variables: snake_case
    macros: "^[A-Z][A-Z0-9_]*$"
    enums: snake_case
    namespaces: snake_case
```

---

## 5. モダナイズ + Fix-it(新設)

### 5.1 モダナイズチェック(KGM-MOD-*)

clang-tidy modernize 系と同等の代表例(詳細 §03 §6):

`use-nullptr`、`use-override`、`use-final`、`use-equals-default`、`use-delete`、`loop-convert`(range-for)、`make-unique`/`make-shared`、`emplace-back`、`redundant-void-arg`、`use-enum`、`unneeded-member-init`、`unique-ptr-return`、`use-std-move`、`deprecated-qt-headers`(サブセット)、`redundant-c-style-cast` ほか。

### 5.2 Fix-it 仕様

- 各 fix 可能 checker は defect とともに **修正候補**を出力:
  `Fix { edits: TextEdit[], confidence, description }`、`TextEdit = { range, replacement }`。
- **適用規則**: 曖昧さなし(AST レベル編集)の修正のみ。同一 TU 内の重複 edit は衝突検出してスキップ+報告。
- **適用パイプライン**: `kagami fix` → edit 収集 → 衝突解決 → 適用 →(任意)`--verify` 再パース → レポート更新。
- **出力**: in-place 適用 / unified patch 出力 / clang-tidy `--export-fixes` 互換 YAML。
- **SARIF**: `results[].fixes[]`(artifactChanges)で GitHub/IDE が消費。
- **既定**: MOD 系 fix 既定有効、STY 系 fix はオプトイン(`kagami fix --only`)。

```console
$ kagami fix --dry-run                 # patch 预览
$ kagami fix --out .                   # in-place 適用
$ kagami fix --only MOD-001,MOD-003    # 対象 checker 指定
$ kagami fix --export-fixes fixes.yaml # clang-tidy 互換エクスポート
```

---

## 6. パフォーマンスチェック(KGM-PRF-*)

clang-tidy performance 系と同等(詳細 §03 §7):

`performance-move-const-arg`、`performance-inefficient-string-concatenation`(ループ内)、`performance-type-promotion-in-math-fn`(float 引数の math 関数)、`performance-no-automatic-move`(一時オブジェクトの値渡し)、`performance-faster-string-find`(1 文字 find)、`performance-unnecessary-value-param`(大型 struct の値渡し→const&)、`performance-enum-size`、`performance-implicit-widening`、`performance-container-count`(count vs find)、`performance-reserve`(ループ前 reserve)ほか。

- エンジン: データフロー + CFG(ループ検出)+ 要約(大型コピー追跡)。

---

## 7. cppcoreguidelines / Portability(KGM-CG-* / KGM-PRT-*)

### 7.1 cppcoreguidelines サブセット

`rule-of-3/5`(special member functions)、`ownership-raw`(所有権の raw pointer)、`bounds`(範囲検証/span)、`virtual-dtor`(基底 virtual dtor)、`narrowing`(初期化/代入)、`catch-by-reference`、`avoid-goto`、`interfaces`(純 virtual)、`gsl` ガイダンス、`no-macro-headers` ほか。
多くは既存 defect checker と重複するため、**ルール(基準)としてマップ**し、レポートで両方から参照する。

### 7.2 Portability / Platform

`win32-types`(DWORD/LONG/HANDLE の持ち方)、型幅依存(`long` vs `long long`、size_t フォーマット)、POSIX 専用 API、アライメント/パッキング、 エンディアンヘルパ、VLA ポータビリティほか。
Platform Profile(§8)と連携し、ターゲットごとの sizeof/型幅で判定。

---

## 8. Library 挙動モデル(新設)

cppcheck の `.cfg` / 各种ツールの関数知識ベースに相当。エンジン共通のセマンティックデータ。

### 8.1 記述内容

| 属性 | 例 |
|---|---|
| format strings | printf 系(書式引数 index、varargs、変換→引数マップ) |
| memory | 確保関数(返り値の所有権、サイズ引数、解放/realloc 対応) |
| 規約 | 失敗時 NULL 返却、errno 設定、pure/副作用なし、alias |
| taint | source/sink/sanitizer 役割(§03 §3 のテイントエンジンに供給) |
| platform | sizeof(int/long/pointer)、型幅、API 可否 |

### 8.2 ファイル形式と組み込み

```yaml
# .kagami/libraries/posix-unsafe.yaml
functions:
  - name: "strcpy|strcat|sprintf"
    taint: { role: sink }
  - name: "getenv"
    taint: { role: source }
  - name: "malloc|calloc"
    memory: { allocates: true, ownership: caller }
```

- **組み込みモデル**: libc、libstdc++/libc++、win32、pthread、よくある OSS(curl、sqlite3、zlib、openssl サブセット)。
- **cppcheck `.cfg` import**: `kagami libs import <file.cfg>`(P3)。
- **Platform Profile**: `win32 / win64 / unix64 / arm64 / eabi*` 等の型幅・API マスク(設定 `platform:`)。

---

## 9. Check Level(新設)

cppcheck `--check-level` 風の予算プロファイル(エンジン予算を一括制御):

| Level | 記号実行 | データフロー/値解析 | 関数間 | テイント深度 | 用途 |
|---|---|---|---|---|---|
| `fast` | off(lint+1 パス) | reaching/live のみ | off | off | pre-commit、大規模 smoke |
| `normal`(既定) | 経路 100k | + 定数/範囲/NULL | on(要約) | 8 | CI、PR gate |
| `exhaustive` | 経路 1M+、反復増 | 深い valueflow | on + 深掘り | 16 | リリース監査、深スキャン |

- `--check-level` / 設定 `analysis.checkLevel`。checker 単位の上書き可。

---

## 10. Diff-aware 解析(新設)

- `--diff-aware <git-ref>`: **イベント位置**が diff hunk 内の defect のみ報告(行レベル filter)。
- `--diff-aware-func`: diff で触れた**関数内**の全 defect を報告(関数レベル)。
- baseline 比較(snapshot 単位)と補完する関係。PR gate 向けで、clang-tidy-diff.py 相当を**ツール内蔵**で提供。

---

## 11. 階層設定と path/header フィルタ(新設)

- **階層設定**: 各ディレクトリに `.kagami.yaml` を置かれ nearest-first で合成。マージ規則: checkers = 除外/追加マージ、style = 置換、analysis = 継承。
- **pathFilters**: glob 単位で checker 除外(例: `src/legacy/**` で `KGM-STY-*`/`KGM-MOD-*` 除外)。
- **headerFilter**: 触发 TU が regex に一致する場合のみヘッダ内 defect を報告(clang-tidy HeaderFilterRegex 相当)。既定: プロジェクトスコープの全ヘッダ。

```yaml
# src/legacy/.kagami.yaml (階層設定の例)
checkers:
  exclude: ["KGM-STY-*", "KGM-MOD-*"]
style:
  naming: { functions: any }
```

---

## 12. Enable Groups と Warnings-as-Errors(新設)

### 12.1 Enable groups

`kagami analyze --enable <groups>` / 設定 `style.groups`:

| group | 内容 |
|---|---|
| `all` | 全て |
| `warning` | defect checker(既定 impact Medium+) |
| `style` | KGM-STY-* |
| `readability` | STY の読みやすさ系サブセット + 命名 |
| `naming` | KGM-STY-017(命名)のみ |
| `modernize` | KGM-MOD-* |
| `performance` | KGM-PRF-* |
| `portability` | KGM-PRT-* |
| `unusedFunction` | KGM-STY-003 のみ |
| `missingInclude` | KGM-STY-018/019 のみ |
| `security` | KGM-TNT-* |
| `concurrency` | KGM-CONC-* |
| `misra` / `cert` | 対応 Rule Pack |

### 12.2 Warnings-as-Errors

```yaml
warningsAsErrors: ["KGM-MOD-*", "KGM-STY-001"]   # glob 指定
```

- error 化された checker の新規検出は gate 失敗(終了コード 1)に反映。

---

## 13. スクリプトルール(P4、cppcheck addon 対抗)

- **Lua 埋め込み**: IR/CFG の visitor API + トークンストリームアクセス + カスタム suppression 登録。
- cppcheck addon(Python)相当の役割を、解析器と同じプロセス・同じ DB 上で動かす(サブプロセス往復なし)。
- 例: threadsafety チェック、独自命名規則、プロジェクト固有の重複検出。

```lua
-- .kagami/scripts/no-raw-new.lua
function on_call(call)
  if call.name == "new" and not call.in_raii then
    report(call, "KGM-SCRIPT-001", "raw new in non-RAII context")
  end
end
```

---

## 14. Parity マトリクス

| 機能 | clang-tidy | cppcheck | KAGAMI | Phase |
|---|---|---|---|---|
| 欠陥検出(深い、関数間) | △(analyzer 統合) | △(valueFlow) | ◎(中核) | P1–P2 |
| 標準準拠(MISRA/CERT) | △(cert) | △(addon/premium) | ◎(Pack) | P2–P3 |
| スタイル/未使用 | ◎(readability/misc) | ◎(style/unused) | ◎(STY) | P1–P2 |
| モダナイズ | ◎(modernize) | — | ◎(MOD) | P2 |
| 自動修正(fix-it) | ◎(-fix) | — | ◎(kagami fix) | P2 |
| パフォーマンスチェック | ◎(performance) | △(一部) | ◎(PRF) | P3 |
| cppcoreguidelines | ◎ | — | ○(サブセット) | P3 |
| portability/platform | △ | ○(--platform) | ○(PRT+Profile) | P3 |
| ライブラリ挙動モデル | △(組み込み) | ◎(.cfg) | ◎(YAML+.cfg import) | P2/P3 |
| Check level | — | ◎ | ◎(fast/normal/exhaustive) | P2 |
| diff-aware | ○(外部スクリプト) | — | ◎(内蔵) | P2 |
| 階層設定 | ◎(.clang-tidy) | △(project cfg) | ◎(.kagami.yaml) | P2 |
| header filter | ◎ | △ | ◎ | P3 |
| suppression(inline) | ○ | ◎ | ◎ | P1 |
| unusedFunction(全体) | ○(misc) | ◎ | ◎ | P1 |
| missingInclude | — | ◎ | ◎ | P1/P3 |
| スクリプト addon | — | ◎(Python) | ○(Lua、P4) | P4 |
| トリアージ/DB | — | — | ◎ | P1 |
| ビルド非依存 | △(compile DB 推奨) | ◎ | ◎(scan+fallback) | P1 |

---

## 15. ベンチマーク(OSS Parity)

| 項目 | 内容 |
|---|---|
| Parity コーパス | 内部コーパス + OSS 実コード(zlib、cJSON、sqlite 部分、redis 部分) |
| 比較対象 | clang-tidy(readability+modernize+performance+bugprone+cert)、cppcheck(`--enable=all --check-level=exhaustive`) |
| 評価 1: 検出重複率 | 両ツールが検出するチェック区分について、KAGAMI が ≥ 80% を検出 |
| 評価 2: ノイズ | KLOC あたりの報告数(スタイル区分、両ツール比) |
| 評価 3: fix 成功率 | 適用後・再解析で修正前 defect が消え、新 defect を増やさない率 ≥ 95% |
| KPI | スタイルパス速度 ≥ フル解析の 5 倍、fix 適用 ≤ スタイルパスの 2 倍 |

- 評価は Phase ごとに自動実行(CI)、Parity レポートを `kagami report` に含める。