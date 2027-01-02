# Impl ADR 0003 — Phase 1 タスク分割(テスト駆動・小単位)

| 項目 | 内容 |
|---|---|
| Status | Accepted(作業規約) |
| Date | 2026-12-26(v2:レビュー改訂) |
| 関連 | spec `05-roadmap` §Phase 1、`02-architecture` §1–7、`03-checkers` §1–2、`04-interfaces` §1/§4 |

## 0. 目的

Phase 1(4–6 か月)を **「小さいけれどテストコードで確認可能な単位」** に分割する。
1 タスク = 1 作業セッション以内に収め、**テストを先に書いてから実装する**。

## 1. 作業規約(ループ)

各タスクは次のサイクルで進める:

1. **選択** — 依存が満たされた未完了タスクから 1 つ選ぶ(この文書の Status 列で管理)
2. **テスト先行(red)** — gtest を書く。fixture(壊し/良しケース)を含め、**失敗することを確認**
3. **実装(green)** — テストが通るまで実装。過剰実装しない(次のタスクに送る)
4. **レビュー** — 自己チェック:
   - [ ] spec 追跡(FR / `KGM-*` / §02 の節をコメントまたは doc 冒頭に明記)
   - [ ] fixture に **bad/good ペア** がある(FP 側も検証)
   - [ ] 決定性(出力の並び順・ハッシュが実行間で安定)
   - [ ] エラー経路(空入力/不正 IR/予算枯渇)で panic しない
   - [ ] `clang-format` + `ctest` グリーン
5. **記録** — Status 列を更新(`[ ]` → `[~]` → `[x]`)、**1 タスク = 1 コミット**

**サイズ規約**: S ≲ 150 LOC、M ≲ 400 LOC(テスト含む)。超えそうなら分割する。

**Fixture 規約**: `tests/fixtures/p1/`(C/C++ 小ファイル、名前 = `KGM` 短縮 + 連番、
bad/good は `_bad` / `_good` 接尾辞)。チェッカー回帰は samples/fuzz と同じ
「parse → analyze → defect 集合をアサート」の形にする。

**既存資産の再利用**: CFG ビルダー(Phase 0)、`kagami parse`、fuzz ハーネス
(新エンジンも `--fuzz` 対象に積む)、samples 5 種。

## 2. タスク一覧

凡例: **依存** = 先に終わっている必要がある task ID。Status は本文で更新。

### E1 — Analysis コア(結果モデル / チェッカー基盤)

| ID | タスク | テスト(主アサーション) | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-01 | `Defect` / `AnalysisResult` モデル(**spec 04 §4 準拠**: id・fingerprint・checker・taxonomy(cwe/standards)・integrity・impact・state・location・function・events・notes)+ JSON 出力 | `Analysis.Model`: 構築・フィールド・JSON 形状(キー/値/エスケープ/順序) | — | S | [x] |
| T-02 | Checker インタフェース v0 + registry(**spec 03 §1** メタデータ: id/name/kind/category/engine/integrity/impact/defaultEnabled) | `Analysis.Registry`: スタブ 2 件登録 → fixture 実行 → id/順序収集 | T-01 | S | [x] |
| T-03 | per-function 解析ドライバ(TU-IR → `analyzeFunction` 呼び) | `Analysis.Driver`: c_basic の全関数をスタブチェッカーが訪問(呼び数アサート) | T-02 | S | [x] |
| T-04 | 予算配管(executor への budget 注入・枯渇计数 + **checkLevel** プロファイル受け、§02 7.5) | `Analysis.Budget`: 上限 2 → executor スタブが 2 回で打ち切り | T-03 | S | [x] |

### E2 — 記号表 / 値ドメイン

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-05 | 記号表 v0(関数単位: local/param/global/field → storage・型、§02 3.2) | `Symtab.Basic`: c_basic の `fact/sum` のシンボル集合・型 | — | S | [x] |
| T-06 | lvalue/rvalue モデル(式 → `Value`: literal/symbol/op/cast) | `Symtab.LValue`: Binary/Assign/Index/Member/Deref の抽出を table-driven | T-05 | S | [x] |
| T-07 | グローバル/record インデックス(name → decl、T-05 の拡張) | `Symtab.Global`: cpp17.cpp の record/enum/typedef 参照 | T-05 | S | [x] |

### E3 — データフロー(関数内)

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-08 | def-use チェーン v0(シンボル別 def/use 点、CFG 順序) | `Dataflow.DU`: `fact()` の `r` の def=1/use=k を順序付きで返す | T-03,T-05 | M | [x] |
| T-09 | 到達性・デッドコード事実(ブロック到達集合) | `Dataflow.Reach`: c_basic `main` の goto/label/switch 経路到達 | T-08 | S | [x] |
| T-10 | **SSA v0**(§02 3.4: φ 挿入 + dominator ツリー + 自然ループ検出) | `Dataflow.SSA`: diamond/loop fixture の φ 配置・dominator・ループ header | T-08 | M | [x] |
| T-11 | **live + definite assignment v0**(§02 3.4。UNINIT 系への供給) | `Dataflow.DA`: 全経路割当 vs 未初期化読出の facts | T-10 | S | [x] |

### E4 — 記号実行エンジン v0

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-12 | executor スケルトン(ワークリスト + 状態 = symbol→value) | `SymExec.Skeleton`: 直線関数の終端状態(値一致) | T-06 | M | [x] |
| T-13 | 分岐モデル化 + パス上限(if/else 2 パス、while 反復上限)+ **integrity 算出** v0(§02 4.2: 条件 Store → 推定) | `SymExec.Branches`: パス数・条件制約・integrity 値 | T-12 | M | [x] |
| T-14 | 状態マージ(join) | `SymExec.Merge`: diamond 合流点 = join(L,R) | T-13 | M | [x] |
| T-15 | 呼び出しモデル v0(既知関数 summary: malloc/free/strlen/abs)+ 単項 fold(- ! ~) | `SymExec.Calls`: 戻り値伝播・malloc→heap 印 | T-12 | M | [x] |
| T-16 | メモリモデル v0(ヒープ object・フィールド・ポインタ追跡) | `SymExec.Memory`: malloc→object、field 格納/読出、free→無効化 | T-15 | M | [x] |
| T-17 | 関数間 v0(単一レベル: callee summary の呼出-site 適用) | `SymExec.Interproc`: 戻り値 + out 引数の summary 反映 | T-15 | M | [x] |

### E5 — 値域 / 整数

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-18 | 区間 lattice + join/meet/widen | `Range.Lattice`: table-driven(境界・非重複・widen 収束) | — | S | [x] |
| T-19 | 値域の式伝播(+・*・++ の overflow 判定) | `Range.Propagate`: 既知区間 a,b に対する結果区間 | T-18,T-12 | M | [x] |
| T-20 | **KGM-INT-001** INTEGER_OVERFLOW | fixture bad/good: checker id + loc アサート | T-19 | S | [x] |
| T-21 | **KGM-INT-002** DIV_BY_ZERO | 定数 0 除算 + 変数(検査なし/あり)2 ペア | T-19 | S | [x] |

### E6 — チェッカー群(defect 23 件 + unused 2 件 = 「約 25」)

P1 ラベル 13 件(T-22…T-34)+ P2 前倒し 8 件(T-35…T-42)+ unused 2 件(T-67)。

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-22 | **KGM-NUL-001** FORWARD_NULL | 分岐検査あり/経路外 bad/good;1 検出 + deref 行 | T-13,T-16 | M | [x] |
| T-23 | **KGM-NUL-002** NULL_RETURNS | 戻り値 NULL 検査なしの呼び出し側 | T-15 | S | [x] |
| T-24 | **KGM-NUL-003** DEREF_AFTER_NULL | NULL 代入後(検査なし)deref | T-13 | S | [x] |
| T-25 | **KGM-NUL-004** NULL_ARITH | NULL 可能性ポインタの演算 | T-13 | S | [x] |
| T-26 | **KGM-MEM-001** LEAK | 全経路未解放 vs 解放経路あり(good) | T-16 | M | [x] |
| T-27 | **KGM-MEM-003** USE_AFTER_FREE | free 後参照 | T-16 | S | [x] |
| T-28 | **KGM-MEM-004** DOUBLE_FREE | 二度目解放 | T-16 | S | [x] |
| T-29 | **KGM-UNINIT-001** UNINIT_SCALAR | 未初期化ローカル読出 | T-11,T-14 | S | [x] |
| T-30 | **KGM-UNINIT-002** UNINIT_PTR | 未初期化ポインタ参照 | T-29 | S | [x] |
| T-31 | **KGM-BUF-001** FORWARD_BUFFER_OVERFLOW | `i<n` vs `i<=n` ペア | T-18,T-19 | M | [x] |
| T-32 | **KGM-BUF-002** BACKWARD_BUFFER_OVERFLOW | 負インデックス経路 | T-31 | S | [x] |
| T-33 | **KGM-LOG-001** DEAD_CODE(CFG 到達のみ、記号実行不要) | return 後/goto 先外;block 単位 | T-09 | S | [x] |
| T-34 | **KGM-LOG-002** DEAD_ERROR_CHECK | 常に真/偽のエラー検査 | T-13 | S | [x] |
| T-35 | **KGM-NUL-005** COMPARE_BEFORE_ASSIGN(P2 前倒し) | 初期化前 NULL 比較 bad/good | T-11 | S | [x] |
| T-36 | **KGM-NUL-006** NULL_ASSIGN_THEN_CHECK(P2 前倒し) | 代入直後検査(デッド検査) | T-13 | S | [x] |
| T-37 | **KGM-MEM-002** RESOURCE_LEAK(P2 前倒し) | fd/FILE* 解放漏れ | T-16 | S | [x] |
| T-38 | **KGM-BUF-003** OFF_BY_ONE(P2 前倒し) | `<`/`<=`・len/len-1 の境界誤り | T-18,T-19 | M | [x] |
| T-39 | **KGM-INT-003** TRUNCATED_CONVERSION(P2 前倒し) | 窄化キャストの値域超過 | T-19 | S | [x] |
| T-40 | **KGM-INT-005** SHIFT_PROBLEM(P2 前倒し) | シフト量 ≥ 幅・負シフト | T-19 | S | [x] |
| T-41 | **KGM-UNINIT-003** UNINIT_MEMBER(P2 前倒し) | 構造体メンバ未初期化 | T-11,T-16 | M | [x] |
| T-42 | **KGM-LOG-005** SELF_ASSIGNMENT(P2 前倒し) | 自己代入 | T-06 | S | [x] |

### E7 — Capture

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-43 | scan モード(TU 列挙 + include/filter) | `Capture.Scan`: dir walk・拡張子・manifest 生成 | — | S | [x] |
| T-44 | **config モデル v0**(`.kagami.yaml` 部分集合 + 階層マージ + checkLevel、spec 04 §2 / §02 7.5・7.7) | `Capture.Config`: yaml 読込・マージ・不正値 | — | M | [x] |
| T-45 | compile_commands.json 取り込み | `Capture.CDB`: fixture db → TU↔flags 対応 | — | S | [x] |
| T-46 | `kagami build` ラッパ記録(偽 compiler スクリプト) | `Capture.Build`: 呼び記録 → compile-db 出力 | T-45 | M | [x] |
| T-47 | TU マニフェスト(`snapshot/capture/manifest.json`) | `Capture.Manifest`: 往復 + 順序決定性 | T-43 | S | [x] |
| T-48 | マクロ/条件分岐(-D が AST に効く、§02 2.3) | `Capture.Macros`: `#if` 分岐切替の AST 差分 | T-45 | M | [x] |

### E8 — Backend(永続化)

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-49 | SQLite スキーマ + store v0(defects/snapshots、§02 6.1) | `Backend.Store`: in-memory DB 挿入・一覧 | T-01 | M | [x] |
| T-50 | Fingerprint(安定 ID、§02 6.2 / ADR D4) | `Backend.Fingerprint`: 再実行/並べ替え安定、loc 変化で同一 | T-49 | M | [x] |
| T-51 | Snapshot 管理(create/list/compare、§02 6.4) | `Backend.Snapshot`: added/fixed 集合 | T-49 | M | [x] |
| T-52 | Suppression(file/line/checker ルール、§04 §3) | `Backend.Suppress`: hit/miss ペア | T-49 | S | [x] |
| T-53 | 増分解析(TU content hash → 未変更スキップ、§02 7.3) | `Backend.Incremental`: 変更 1 TU のみ再解析 | T-43,T-49 | M | [x] |
| T-54 | 決定性(10 実行 snapshot ハッシュ一致、§02 7.4) | `Backend.Determinism`: ハッシュ列一致 | T-51 | S | [x] |
| T-55 | **並列解析 v0**(--jobs、TU 単位ワーカー + 決定論的集約、§02 7.1・7.2) | `Backend.Parallel`: jobs=1 と jobs=4 の結果一致 | T-49 | M | [x] |

### E9 — Reports / CLI

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-56 | JSON レポート(+ `--min-integrity` フィルタ) | `Report.Json`: フィールドスキーマ | T-49 | S | [x] |
| T-57 | SARIF 2.1.0(§04 §5: rule/results/codeFlows/partialFingerprints) | `Report.Sarif`: 構造アサート | T-56 | M | [x] |
| T-58 | HTML レポート(単一ファイル) | `Report.Html`: id 含む smoke | T-56 | M | [x] |
| T-59 | `kagami analyze` CLI(fixture dir → レポート) | CLI テスト: 出力ファイル + 終了コード | T-43,T-49 | M | [x] |
| T-60 | `kagami report` / `snapshot` / `diff` CLI | CLI テスト | T-51,T-56 | M | [x] |
| T-61 | **`kagami triage` / `rules` / `config` CLI**(§04 §1.9–1.11) | CLI テスト: 状態設定・rules 一覧・config 表示 | T-52,T-44 | M | [x] |
| T-62 | 終了コード + CI レシピ(quality gate) | gate 終了コードを table-driven | T-59 | S | [x] |
| T-63 | **diff-aware レポート filter**(`--diff-aware` / `--diff-aware-func`、§02 7.6) | hunk/関数レベルの報告フィルタ | T-56 | S | [x] |

### E10 — Dashboard

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-64 | REST API v0(`/api/defects` `/api/snapshots` `/api/rules`、§04 §6.2) | `Dash.Api`: エンドポイント応答 | T-49 | M | [x] |
| T-65 | `kagami serve` + 静的ページ(Overview/Defects/詳細/Rules/Snapshots) | serve smoke: HTTP 200 + データ包含 | T-64 | M | [x] |
| T-66 | triage 双方向同期(CLI ↔ API 状態ラウンドトリップ) | `Dash.Triage`: 双方向一致 | T-64,T-52 | M | [x] |

### E11 — Style / OSS Parity(spec 06)

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-67 | **unusedVariable / unusedFunction**(scan モードでも動作、25 件目の内訳) | fixture: 使用/未使用変数・関数 | T-43 | M | [x] |
| T-68 | Style パス予算(フル解析 ≥ 5 倍速度) | bench: style-only vs full 速度比 | T-67 | S | [x] |

### E12 — コーパス / 受入

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-69 | **コーパス ハーネス**(ラベル形式 `.expected` + runner + 検出率/FP 報告) | `Corpus.Rate`: ラベル付き fixture の率計算 | T-22…T-42 | M | [x] |
| T-70 | **コーパス作成 ≥ 400 件**(E6 fixture + 手書き + 既知 defect サンプル) | `Corpus.Seed`: 件数 + ラベル検証 | T-69 | M | [x] |
| T-71 | 受入実行(実 2 プロジェクト ≤ 15 分、増分 ≤ 60 秒) | bench スクリプト + 記録値(roadmap 基準) | 全 | M | [x] |

### E13 — Phase 1 レビュー指摘の P0([docs/review/0001](../review/0001-phase1-review.md))

| ID | タスク | テスト | 依存 | Status |
|---|---|---|---|---|
| T-72 | R29: 新規 clone からのビルド | CI のクリーンビルド | — | [x] |
| T-72a | R29 の残り: Linux でのビルドと CI ジョブ(`support.h` の `_popen`/`_getpid`、Linux preset、`Acceptance.BenchSmoke`) | CI の Linux ジョブ(2026-12-30 の run 52565716178 で Windows・Linux とも合格) | T-72 | [x] |
| T-73 | R03: CFG の辺の修正 | `tests/review/r03_test.cpp` | — | [x] |
| T-73a | R03 の残り: `try`→`catch`・range-for の辺、`[[noreturn]]`/`_Noreturn` の属性判定 | `tests/cfg_test.cpp` | T-73,T-74 | [x] |
| T-74 | R04: frontend の lowering 欠落の修正 | `tests/review/r04_test.cpp` | — | [x] |
| T-74a | R04 の残り: マクロ由来の整数リテラルの値を Clang の評価結果から取る(`true`・`INT_MAX`・別ファイルのマクロ) | `tests/review/r04_test.cpp` | T-74,T-77 | [x] |
| T-75 | R05,R26: 偽の成功とパス正規化 | `tests/review/r05_test.cpp`、`tests/review/r26_test.cpp` | — | [x] |
| T-76 | R16,R17: fingerprint v2 と DB スキーマ | `tests/review/r16_test.cpp`、`tests/review/r17_test.cpp` | — | [x] |
| T-76a | R16 の残り: クラス外で定義したメンバ関数の所属クラスと、テンプレート実引数を関数の識別子に含める | `tests/review/r16_test.cpp` | T-74,T-76 | [x] |
| T-77 | R13,R24: 整数の幅・値域と executor の修正 | `tests/review/r13_test.cpp`、`tests/review/r24_test.cpp` | — | [x] |
| T-78 | R06: 独立コーパスと指標の是正 | `tests/review/r06_test.cpp` | — | [x] |
| T-78a | R06 の残り: 作成者と別の確認者によるラベルの独立確認(元のラベルを見ずに判定して突き合わせ、`reviewer` を記録) | `CorpusEval.*` | T-78 | [x] |
| T-78b | R06 の残り: checker 移行後に評価用を測り直し、P1 の目標(Recall 75% 以上、FDR 20% 以下)を判定(結果: 評価用の Recall 69% で未達、FDR は達成) | `docs/impl/corpus-eval-baseline.md` | T-78a,T-80,T-80a,T-80b | [x] |
| T-79 | R02,R10: 共通の経路別エンジン | `tests/review/r02_test.cpp`、`tests/review/r10_test.cpp` | T-73,T-74,T-77 | [x] |
| T-79a | T-79 の残り: 探索が上限で打ち切られた関数の情報を DB に保存し、`report` でも表示する | `tests/review/r01_test.cpp` | T-79,T-83 | [x] |
| T-80 | R07,R08,R09: NULL_RETURNS・NULL_ARITH・RESOURCE_LEAK を共通エンジンへ移す。解析が不完全な TU では「常に真/偽」を報告しない | `tests/review/r07_test.cpp`、`tests/review/r08_test.cpp`、`tests/review/r09_test.cpp` | T-79 | [x] |
| T-80a | R11: UNINIT_SCALAR・UNINIT_MEMBER・UNINIT_PTR を共通エンジンへ移す | `tests/review/r11_test.cpp` | T-79 | [x] |
| T-80b | R10 の残り: 整数系・バッファ系・COMPARE_BEFORE_ASSIGN を共通エンジンへ移し、名前をキーにした状態をなくす | `tests/review/r10_test.cpp` | T-79 | [x] |
| T-81 | R15: システムヘッダ・重複・位置 | `tests/review/r15_test.cpp` | T-74,T-75 | [x] |
| T-82 | R22: ビルド情報の取り込み | `tests/review/r22_test.cpp` | T-75,T-76 | [x] |
| T-83 | R01: analyze 結果の保存と E2E(R05 の残り: TU の状態を保存し、失敗 TU の既存 defect を fixed にしない) | `tests/review/r01_test.cpp` | T-75,T-76 | [x] |

### E14 外部ベンチマークで検出率を上げる

公開ベンチマークで測り、見逃しの原因を直す。測り方と結果は [0004](0004-external-benchmarks.md)。
評価用(holdout)のケースは、調整中は中身もケース名も見ない。

| ID | 内容 | 確認 | 依存 | Status |
|---|---|---|---|---|
| T-84 | 評価ハーネス `tools/bench` と CASTLE・Juliet 1.3.1 の読み込み、最初の計測 | `kbench.py score` | T-80b | [x] |
| T-85 | SATE6(Wireshark 1.2、SQLite 3.21)の読み込みと最初の計測([結果](bench/sate6.md)。SQLite は埋め込まれた欠陥が合体版ソース向けで、分割ソースでは 24 本中 16 本が不完全 → T-89 の後に測り直す) | 同上 | T-84 | [x] |
| T-86 | SV-COMP 2026(メモリ安全・オーバーフロー・Juliet 以外)の読み込みと最初の計測 | 同上 | T-84 | [x] |
| T-87 | SecVulEval・LLM4Security の読み込みと最初の計測(単体で解析できる範囲を明記) | 同上 | T-84 | [x] |
| T-88 | 関数間解析: 呼び出し先を文脈ごとに中へ入って調べ、欠陥も報告する。大域定数・関数ポインタ・回数の決まったループの値も追う | `tests/bench/t88_test.cpp`、Juliet・CASTLE | T-84 | [x] |
| T-89 | ファイルをまたぐ解析: 別の翻訳単位の関数と大域変数を解決する | 同 t89 | T-88 | [x] |
| T-90 | バッファの大きさと文字列長: 標準ライブラリの読み書き関数、ヒープ・alloca・途中を指すポインタ | 同 t90 | T-84 | [x] |
| T-91 | テイント: 入力関数 → 注入・パス・書式・確保サイズ・ループ回数・整数演算と変換 | 同 t91 | T-84 | [x] |
| T-92 | 解放の誤り: INVALID_FREE、DELETE_MISMATCH、資源の二重解放、途中を指すポインタの解放 | 同 t92 | T-84 | [x] |
| T-93 | API の誤用と安全でない設定: 戻り値、弱い暗号、直書きの秘密、危険な関数、sizeof、一時ファイル | 同 t93 | T-84 | [x] |
| T-94 | 制御フローと論理の誤り: 無限ループ・再帰、到達できる assert、switch、常に真偽、無駄な代入、ロック | 同 t94 | T-84 | [x] |
| T-95 | 確保・解放の包み関数: 関数の中身から推定し、設定でも名前を足せる(`xmalloc`、`g_free` など)。終了関数の推定(`if (0) ; else abort();`)と、条件つきで終了する関数(`assume(p)`)の条件の反映も含む | 同 t95、見逃し分析([realworld](bench/realworld.md)、[svcomp](bench/svcomp.md)) | T-88,T-92 | [x] |
| T-96 | 構造体メンバー・引数・大域変数を通るサイズと所有権: メンバーが示す長さ、大域変数や構造体に残ったままのリーク | 同 t96、同上 | T-88,T-90 | [x] |
| T-97 | 欠陥のないプログラムへの誤報を減らす: 連結リストの不変条件、「null を返しうる」の文脈、余分な null 検査。再現コードは [svcomp](bench/svcomp.md)、実コードでの誤報の型は [realworld](bench/realworld.md)(ループで要素ごとに解放、末尾の 1 要素配列、添字と無関係な配列への OFF_BY_ONE など) | 同 t97、SV-COMP の clean 側 | T-88 | [ ] |
| T-97a | T-97 のうちバッファ系(FORWARD/BACKWARD_BUFFER_OVERFLOW、OFF_BY_ONE)の実コードでの誤報。抜き取りは `tools/bench/sample_reports.py` | 同 t97、SecVulEval の調整用で抜き取り 40 件の正誤を記録 | T-90 | [x] |
| T-97b | T-97 のうち経路解析系(FORWARD_NULL、NULL_ARITH、USE_AFTER_FREE、DOUBLE_FREE、LEAK、UNINIT_*、DIV_BY_ZERO)の実コードでの誤報 | tests/bench/t97b_test.cpp、SecVulEval の調整用で抜き取り 40 件の正誤を記録 | T-88 | [x] |
| T-97c | T-97 のうちテイントと整数(TNT-*、INTEGER_OVERFLOW、TRUNCATED_CONVERSION、DIV_BY_ZERO のテイント分)の誤報。評価スイートを見ずに書いた「安全な書き方」のプログラム集で確かめる | tests/bench/t97c_test.cpp と安全なプログラム集(報告 0 件)、実コードで抜き取り 40 件の正誤を記録 | T-91 | [x] |
| T-98 | 全ベンチマークの測り直し(SATE6 SQLite は統合ソースで)と、次の見逃し分析 | [0004](0004-external-benchmarks.md) | T-88〜T-97 | [x] |
| T-99 | 深い式や入れ子で解析器が落ちない: 解析スレッドに大きなスタックを持たせ、それでも深すぎる関数は「解析できない」として扱う(1 万項の `x+x+…` で異常終了する) | 同 t99。Windows と Linux、`--jobs 1` と複数で、10 万項の式・深い `if`/`else if`・長い連結が正常終了 | - | [x] |
| T-100 | 残った見逃しの系統的な解消: Juliet・CASTLE の調整用で見逃しを原因別に分け、一般的な規則で直せるものを直す(戻り値の無視、未初期化、C++ の確保と解放、別関数に渡したサイズ、Windows API の解析用ヘッダーなど) | 同 t100、原因別の表を docs/impl/bench/juliet.md に記録 | T-89,T-97b | [x] |
| T-101 | 入力を読む関数の範囲外読み取り: 終端の検査より前・検査した長さを超える・検査のない読み取り(T-96 の続き。先に読んで後で検査、一部の読み取りだけを守る長さの引数) | 同 t101、[realworld](bench/realworld.md) | T-96,T-98 | [x] |
| T-102 | 添字と範囲検査の誤り: 0 になりうる長さの `n - 1`、使った後の検査、常に真の範囲検査、検査式そのもののオーバーフロー | 同 t102 | T-98 | [x] |
| T-103 | 固定長の配列・表を、入力のバイトや構造体メンバーの値まで添字にする誤り | 同 t103 | T-96,T-98 | [x] |
| T-104 | 実コードの解放ラッパー、null を返すライブラリ関数(`localtime` など)、リストの終端を越える走査、1 要素足りない確保 | 同 t104 | T-95,T-98 | [x] |
| T-105 | 正しいプログラムへの報告を減らす: SV-COMP の調整用 43 件(`NULL_RETURNS` を除く)と Juliet の調整用 92 件を原因別に直す | 同 t105、[svcomp](bench/svcomp.md) | T-98 | [x] |
| T-106 | SecVulEval の改善が評価用に出ない問題(調整用 9→21、評価用 7→7)への対策: 調整用をプロジェクト単位で「規則を作る側」と「確かめる側」に分け、見逃しの原因を解析エンジンの状態(未到達・手数の上限・大きさ不明・値不明)で機械的に集計し、多い原因から一般的な改善を選ぶ | `tools/bench/`、[0004](0004-external-benchmarks.md) | T-101..T-105 | [x] |
| T-107 | 外部入力の出どころ: プログラム自作の読み取り関数(戻り値、出力引数、メンバー)を定義と使われ方から入力とみなす。入力のオフセットをポインタ演算・コピー長でも追う | `engine/taint.cpp`、`checkers/taint_checkers.cpp`、bench t107 | T-106 | [x] |
| T-108 | 検査と使用の順序: 既にある「読む前に長さを調べたか」の規則の抑制を見直す(要素 0、`p < end` だけの検査、残り個数による検査、`memcmp` など)。中身だけで止まる走査、空文字列の `s[strlen(s)-1]` | `checkers/checked_bytes.cpp`、`index_checks.cpp`、`data_bounds.cpp`、bench t108 | T-106 | [x] |
| T-109 | バッファの大きさ: 確保した場所からメンバーの組(データと個数)を学ぶ。記号の大きさと `i < n` から `b[i+k]` を判定。入力で決まる大きさの最小値 | `engine/buffers.cpp`、`engine/members.cpp`、`checkers/buffer_access.cpp`、bench t109 | T-106 | [x] |
| T-110 | 探索: 分岐の多い呼び出し先で見つけた欠陥を捨てない(関数自体の上限を 10 倍にしても検出は増えないので、上限は上げない)。ループの一般化で別名を保つ。`goto` で初期化を飛び越した変数 | `engine/path_engine.cpp`、`engine/call.cpp`、bench t110 | T-106 | [x] |
| T-111 | null と関数の役割: `memcpy` などの null 引数、確保結果をメンバーに入れたまま未検査、多くの呼び出しで検査される戻り値、自作アロケーター、条件付き解放 | `engine/models.cpp`、`external_models.cpp`、null 系 checker、bench t111 | T-106 | [x] |
| T-112 | 仮の入力を置いて調べる(ユーザー提案): 引数の「ポインタ＋長さ」を長さ未知の領域、文字列を空・終端なし・長大として仮定し、範囲外になる入力例を求める。報告は裏付け(同じ関数の別の場所での検査、同じファイルの呼び出し元、外部入力)があるときだけ | `engine/`、bench t112 | T-107,T-109 | [ ] |
| T-113 | 仮の入力で実際に動かして報告を確かめる機能の設計(関数単位のハーネス生成＋AddressSanitizer)。実プロジェクト用 | `docs/spec/` | T-112 | [ ] |

**計 73 タスク(S: 39 / M: 34)**。checker 25 件 = defect 23(T-22…T-42)+ unused 2(T-67)。

## 3. マイルストーン

| M | 範囲 | 終わりの状態(テストで確認) |
|---|---|---|
| M1 コア骨格 | E1–E3(T-01…T-11) | fixture 関数を分析し、SSA/def-use/到達/DA の事実がテストで固定 |
| M2 エンジン + checker | E4–E6(T-12…T-42) | **23 defect checker が fixture で green**、fuzz にも積える |
| M3 Capture + Backend | E7–E8(T-43…T-55) | scan/config/build 取り込み → DB → snapshot/増分/並列/決定性 |
| M4 Reports + Dashboard | E9–E10(T-56…T-66) | JSON/SARIF/HTML + 全 CLI + triage 同期 + diff-aware |
| M5 Parity + 受入 | E11–E12(T-67…T-71) | unused 検出、コーパス率、roadmap 受入基準充足 |

## 4. 受入基準トレーサビリティ(roadmap §Phase 1)

| 受入基準 | 担当タスク |
|---|---|
| 1. 実 2 プロジェクト ≤ 15 分 / 増分 ≤ 60 秒 | T-53, T-55, T-68, T-71 |
| 2. コーパス ≥ 400 件 検出率 ≥ 75% / FP ≤ 20% | T-69, T-70(+ E6 全件) |
| 3. サンプル 3 既知 defect + fingerprint 安定 | T-50, T-70, T-71 |
| 4. ダッシュボード triage 双方向同期 | T-64, T-65, T-66 |
| 5. 決定性(10 実行ハッシュ一致) | T-47, T-50, T-54 |
| 6. Style パス 5 倍 + unused scan 動作 | T-67, T-68 |

## 5. 進め方の注意(Phase 0 から引き継ぐ教訓)

- **libclang の癖は ADR 0001 に随時追記**(fuzz で発見した 4 件が先例)。
  frontend 改修が混入する作業は即記録。
- **新エンジンは fuzz ハーネスに載せる**: T-12 以降、`kagami analyze --once <file>`
  を child モードとして `kagami_fuzz` に登録すれば、ジェネレータ入力そのまま
  エンジン crash hunt になる(Phase 0 で 4 件発見の実績)。
- **大きい TU は gate する**(sqlite 教訓): 受入・bench は `KAGAMI_FULL_SAMPLES`
  規約に従い、通常 ctest は高速セット。
- **integrity / checkLevel は縦断**: T-01(字段)→ T-04(予算)→ T-13(算出)→
  T-56(報告 filter)。各タスクで欠けず carry する。
- タスクを途中で分割したら**この文書に追記**(枝番 `T-20a` 等)して Status 管理を
  単一情報源にする。

## 6. 改訂履歴

| ver | 日 | 内容 |
|---|---|---|
| v1 | 2026-12-25 | 初版 56 タスク |
| v2 | 2026-12-26 | レビュー改訂(spec/roadmap 突合): **SSA v0**(T-10)、**live+DA v0**(T-11)、**config v0**(T-44)、**並列 v0**(T-55)、**triage/rules/config CLI**(T-61)、**P2 checker 8 件前倒し**(T-35…T-42、「約25」充足)、**diff-aware**(T-63)、integrity 縦断注記、コーパス分割(T-69/T-70)、**全採番振り直し 56 → 73** |