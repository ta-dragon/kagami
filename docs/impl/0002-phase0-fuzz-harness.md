# Impl ADR 0002 — Phase 0 Fuzz Harness & Sample Projects

| 項目 | 内容 |
|---|---|
| Status | Accepted |
| Date | 2026-12-25 |
| 関連 | spec `05-roadmap` §Phase 0(受入基準)、ADR `0001`(frontend) |

## Context

- Phase 0 受入基準: 「TU 解析を 1 時間 fuzz(クラッシュ 0 目標)」+「サンプル 5 プロジェクトで完走」。
- 制約: **MSVC に libFuzzer がない**(clang 専用ツール)。ASan build も DLL  pairing  problem あり(0xC0000135 で起動不能だった既往)。
- 子プロセスがクラッシュしても**どの入力か特定できる**必要がある(バッチ内の crash 同定)。
- カバレッジフィードバックなしだと corpus が無指針に成長する。

## Decision

### 1. Supervisor / child ファーミング(`tools/fuzz/kagami_fuzz.exe`)

```
kagami_fuzz --fuzz [opts]     supervisor: 入力生成/変異 → 子起動 → 監視
kagami_fuzz --batch <dir>     child: dir 内全ファイルを解析、ログ出力
kagami_fuzz --once <file>     child: 単一ファイル(crash 再現・デバッグ用)
```

- 子はバッチ毎に **`PROGRESS <i> <path>` を flush 出力してから解析**する。
  クラッシュ(0xC0000005 等)しても supervisor はログの最後の PROGRESS から
  **クラッシュ入力 1 件を特定**し `out/crashes/crash-N.<ext>` へ保存(先頭に
  `/* KAGAMI-FUZZ crash: ... */` ヘッダ)。
- 子起動は `CreateProcess` + `WaitForSingleObject(timeout)`。**timeout 検出 →
  TerminateProcess → バッチ dir を `out/timeout-N/` へ退避**(ハング入力の切り分け)。
- 子の stdout/stderr は `out/progress.log` へリダイレクト。
- 終了コード: 0=clean / 1=crash 検出 / 2=usage·spawn エラー(CTest 判定用)。

### 2. カバレッジフィードバック(自前、 lightweight)

- frontend が lowering 中に **(ns<<24 | kind) トークン**を収集:
  ns=1 cursor kind / 2 CXType kind / 3 IR node kind → `ParseResult::coverage`。
- supervisor は大域集合 `globalCov` を保持。バッチで**新規トークン**が出た
  バッチの全入力を `out/corpus/` へ保存し変異プールへ追加(上限 4000)。
- libFuzzer のエッジカバー리지ではないが、**「新種を映した入力」を選ぶ**
  という本質は同一。MSVC 単独で完結するのが利点。

### 3. 入力生成

- **文法ベースジェネレータ**(`fuzz_gen.cpp`): C/C++ 切替、namespace/record/
  enum/typedef/union/ビットフィールド/関数ポインタ/可変引数/テンプレート/
  virtual·継承/ctor 初期子リスト、switch fallthrough・空セグメント、
  goto/label( forward 含む)、dangling else、深nesting、sizeBudget 付き。
  ヘッダ非依存(システムヘッダなしで完走)。
- **mutator**(`fuzz_mutate.cpp`): バイト flip/置換/挿入/削除/重複、行 swap/
  重複、identifier 置換、演算子置換、**splice**(2 入力の半分結合)。
- 重複排除は FNV-1a。

### 4. サンプルプロジェクト(`tools/fetch-samples.ps1`)

`samples/external/`(git-ignore、fetch スクリプトで再現取得):

| プロジェクト | 内容 | 用途 |
|---|---|---|
| zlib 1.3.1 | 実 C ライブラリ(TU 10 程度) | 現実的 TU 解析 |
| cJSON 1.7.18 | 小規模 C | 同上 |
| sqlite 3.55 amalgamation | 単一 25 万行 TU | **解析ストレステスト** |

`tests/samples_test.cpp` が全サンプルを parameterized test 化(外部不在は skip)。

## Results(初回セッション実測)

- 20 秒(smoke): 1,150 入力 → **クラッシュ率 ~4%** を検出 → 即修正(下記)。
- 5 分: **14,450 入力 / クラッシュ 0 / cov 139 tokens / corpus 458 / 48 入力/秒**、clean exit。
- 検出クラッシュ 2 件( both frontend、both fuzz で初発見 ):
  1. **`clang_Type_getSizeOf` が error 型(未宣言 identifier)でクラッシュ**
     (0xC0000005、`clang_remap_dispose` 内)。Unexposed 除外では不十分 →
     **canonical kind ホワイトリスト**方式に変更(ADR 0001 quirks 表にも追記)。
  2. **sqlite3.c でスタックオーバーフロー**(0xC00000FD): 深い lowering 再帰 vs
     MSVC 既定 1MB スタック → 全 exe に `/STACK:16777216`(16MB)。
- ファーミング自体のバグ 1 件(ジェネレータの `indent_` 負値 → `string::append`
  暴走)も smoke で即検出。

### 既知の遅点(sqlite3.c)と最適化

- sqlite3.c(25 万行)の Debug 解析、修正前の症状: **18.5 分+/pass、37 分超 / 6.6GB
  で未完走**(per-node cost が deflate 比 8–9 倍且つ TU 規模で増大 = superlinear の兆候)。
- 原因と対策(すべて適用済):
  1. **DeclRef 解決の順序**: cheap な `declNodes_` ハッシュを先、`clang_getCursorUSR`
     (miss 時にのみ生成)+ USR memo(`defMemo_`)で callee 本体の再 lowering を排除。
  2. **`opTextAdjacent`**: operator cursor の `clang_getCursorSpelling` は extent
     全体(= 入れ子式では部分式全体)を tokenize するため O(n²)。子 cursor の
     **隣接 range(1–2 トークン)** からの抽出に変更。`clang_tokenize` の range は
     **end 込み**なため e 位置のトークンで break する(CXSourceLocation 同値判定)。
     unary は prefix/postfix を extent/kid の start 一致で判定。
  3. **`/STACK:16777216`**: 深い lowering 再帰 vs MSVC 既定 1MB スタック。
- 結果(実測、Debug、単一 pass): **~13 分 / ピーク ~7.2GB**(warmup 含む 2 pass で
  33.7 分、2 pass 目はメモリ圧で ~20 分)。修正比 ~1.3–1.5x。主因は **per-node の
  libclang 呼び出し数 × ノード実数(2 千万級)の線形乘** — アルゴリズムではなく
  定数・実数の問題。残 backlog: Release build(5–10x 期待)、spelling/presumed-location
  キャッシュ、implicit ラッパーのスキップ(ノード数削減)。
- CTest: samples の TIMEOUT は 3600s。**sqlite は `KAGAMI_FULL_SAMPLES=1` で
  ゲート**(単一 pass ~25–35 分 / ~7.6GB — CI・通常 ctest は高速セット:
  自作 3 + fuzz seeds 8 + zlib 10 + cJSON 2 = 23 ケース + Fuzz.Smoke)。

## Consequences

- **(+) 外部依存ゼロ**: MSVC + CMake だけでファージング可能、CI にも乗せられる
  (`Fuzz.Smoke` ctest + 60s ワークフローステップ)。
- **(+) crash 同定が O(1)**: PROGRESS protocol によりバッチ 100 件でも 1 プロセス
  起動で特定可能(再実行 bisect 不要)。
- **(−) エッジカバレッジではない**: kind 集合のみ。式パス網羅は弱い。
- **(−) 単一プロセ ス**: 48 入力/秒。`--jobs` 並列化は Phase 1 以降。

## Future work

1. Clang tooling 開発ライブラリ入手時: 本物を **libFuzzer harness**(`LLVMFuzzerTestOneInput`)
   として併設し、両者の入力を相互回流し合う。
2. ASan 併用 run(DLL pairing は `clang_rt.asan_dynamic-x86_64.dll` の同梱で解決済みの既往)。
3. `--jobs N` 並列 supervisor、辞書(キーワード/演算子)付き変異。
4. cov トークンを「関数/チェックパー」粒度へ細分化(Phase 1 の mid-end と連携)。