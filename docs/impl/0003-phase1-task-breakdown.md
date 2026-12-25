# Impl ADR 0003 — Phase 1 タスク分割(テスト駆動・小単位)

| 項目 | 内容 |
|---|---|
| Status | Accepted(作業規約) |
| Date | 2026-12-26 |
| 関連 | spec `05-roadmap` §Phase 1、`02-architecture` §1–7、`03-checkers` §2、`04-interfaces` |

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
   - [ ] 決定性(出力の並び順・ハッシュが実行間稳定)
   - [ ] エラー経路(空入力/不正 IR/预算枯渇)で panic しない
   - [ ] `clang-format` + `ctest` グリーン
5. **記録** — Status 列を更新(`[ ]` → `[~]` → `[x]`)、**1 タスク = 1 コミット**

**サイズ規約**: S ≲ 150 LOC、M ≲ 400 LOC(テスト含む)。超えるら分割する。

**Fixture 規約**: `tests/fixtures/p1/`(C/C++ 小ファイル、名前 = `KGM` 短縮 + 連番、
bad/good は `_bad` / `_good` 接尾辞)。チェッカー回帰は samples/fuzz と同じ
「parse → analyze → defect 集合をアサート」の形にする。

**既存資産の再利用**: CFG ビルダー(Phase 0)、`kagami parse`、fuzz ハーネス
(新エンジンも `--fuzz` 対象に積む)、samples 5 種。

## 2. タスク一覧

凡例: **依存** = 先に終わっている必要がある task ID。Status は `0003` 本文で更新。

### E1 — Analysis コア(結果モデル / チェッカー基盤)

| ID | タスク | テスト(主アサーション) | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-01 | `Defect` / `AnalysisResult` モデル(checker id・category・severity・loc・message・path trace・fingerprint 字段) | `Analysis.Model`: 構築・字段・JSON 往復 | — | S | [ ] |
| T-02 | Checker インタフェース v0 + registry(`id/name/category/severity` + `run(ctx) → defects`) | `Analysis.Registry`: スタブ 2 件登録 → fixture 実行 → id/順序収集 | T-01 | S | [ ] |
| T-03 | per-function 解析ドライバ(TU-IR → `analyzeFunction` 呼び) | `Analysis.Driver`: c_basic の全関数をスタッチェッカーが訪問(呼出数アサート) | T-02 | S | [ ] |
| T-04 | パス予算の配管(executor への budget 注入・枯渇计数) | `Analysis.Budget`: 上限 2 → executor スタブが 2 打ち切り | T-03 | S | [ ] |

### E2 — 記号表 / 値ドメイン

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-05 | 記号表 v0(関数単位: local/param/global/field → storage・型) | `Symtab.Basic`: c_basic の `fact/sum` のシンボル集合・型 | — | S | [ ] |
| T-06 | lvalue/rvalue モデル(式 → `Value`: literal/symbol/op/cast) | `Symtab.LValue`: Binary/Assign/Index/Member/Deref の抽出表driven | T-05 | S | [ ] |
| T-07 | グローバル/record インデックス(name → decl、T-05 の拡張) | `Symtab.Global`: cpp17.cpp の record/enum/typedef 引 ket | T-05 | S | [ ] |

### E3 — データフロー(関数内)

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-08 | def-use チェーン v0(シンボル別 def/use 点、CFG 順序) | `Dataflow.DU`: `fact()` の `r` の def=1/use=k を順序付きで返回 | T-03,T-05 | M | [ ] |
| T-09 | 到達性・デッドコード事実(ブロック到達集合) | `Dataflow.Reach`: c_basic `main` の goto/label/switch 経路到達 | T-08 | S | [ ] |

### E4 — 記号実行エンジン v0

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-10 | executor スケルトン(ワークリスト + 状態 = symbol→value) | `SymExec.Skeleton`: 直線関数の終端状態(値一致) | T-06 | M | [ ] |
| T-11 | 分岐モデル化 + パス上限(if/else 2 パス、while 反復上限) | `SymExec.Branches`: パス数・条件制約の store | T-10 | M | [ ] |
| T-12 | 状態マージ(join) | `SymExec.Merge`: diamond 合流点 = join(L,R) | T-11 | M | [ ] |
| T-13 | 呼出モデル v0(既知関数 summary: malloc/free/strlen/abs) | `SymExec.Calls`: 戻り値伝播・malloc→heap 印 | T-10 | M | [ ] |
| T-14 | メモリモデル v0(ヒープ object・フィールド・ポインタ追跡) | `SymExec.Memory`: malloc→object、field 格納/読出、free→無効化 | T-13 | M | [ ] |
| T-15 | 関数間 v0(単一レベル: callee summary の呼出_site 適用) | `SymExec.Interproc`: 戻り値 + out 引数の summary 反映 | T-13 | M | [ ] |

### E5 — 値域 / 整数

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-16 | 区間 lattice + join/meet/widen | `Range.Lattice`: table-driven(境界・非重叠・widen 収束) | — | S | [ ] |
| T-17 | 値域の式伝播(+・*・++ の overflow 判定) | `Range.Propagate`: 既知区間 a,b に対する結果区間 | T-16,T-10 | M | [ ] |
| T-18 | **KGM-INT-001** INTEGER_OVERFLOW | fixture bad/good: checker id + loc アサート | T-17 | S | [ ] |
| T-19 | **KGM-INT-002** DIV_BY_ZERO | 定数 0 除算 + 変数(検査なし/あり)2 ペア | T-17 | S | [ ] |

### E6 — 初回チェッカー群(P1 15 件)

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-20 | **KGM-NUL-001** FORWARD_NULL | 分岐検査あり/経路外 bad/good;1 検出 + deref 行 | T-11,T-14 | M | [ ] |
| T-21 | **KGM-NUL-002** NULL_RETURNS | 戻り値 NULL 検査なしの呼出側 | T-13 | S | [ ] |
| T-22 | **KGM-NUL-003** DEREF_AFTER_NULL | NULL 代入後(検査なし)deref | T-11 | S | [ ] |
| T-23 | **KGM-NUL-004** NULL_ARITH | NULL 可能性ポインタの演算 | T-11 | S | [ ] |
| T-24 | **KGM-MEM-001** LEAK | 全経路未解放 vs 解放経路あり(good) | T-14 | M | [ ] |
| T-25 | **KGM-MEM-003** USE_AFTER_FREE | free 後参照 | T-14 | S | [ ] |
| T-26 | **KGM-MEM-004** DOUBLE_FREE | 二度目解放 | T-14 | S | [ ] |
| T-27 | **KGM-UNINIT-001** UNINIT_SCALAR | 未初期化ローカル読出 | T-10,T-12 | S | [ ] |
| T-28 | **KGM-UNINIT-002** UNINIT_PTR | 未初期化ポインタ参照 | T-27 | S | [ ] |
| T-29 | **KGM-BUF-001** FORWARD_BUFFER_OVERFLOW | `i<n` vs `i<=n` ペア | T-16,T-17 | M | [ ] |
| T-30 | **KGM-BUF-002** BACKWARD_BUFFER_OVERFLOW | 負インデックス経路 | T-29 | S | [ ] |
| T-31 | **KGM-LOG-001** DEAD_CODE(CFG 到達のみ、記号実行不要) | return 後/goto 先外;block 単位 | T-09 | S | [ ] |
| T-32 | **KGM-LOG-002** DEAD_ERROR_CHECK | 常に真/偽のエラー検査 | T-11 | S | [ ] |

### E7 — Capture

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-33 | scan モール(TU 列挙 + 設定の include/filter) | `Capture.Scan`: dir walk・拡張子・manifest 生成 | — | S | [ ] |
| T-34 | compile_commands.json 取り込み | `Capture.CDB`: fixture db → TU↔flags 対応 | — | S | [ ] |
| T-35 | `kagami build` ラッパ記録(偽 compiler スクリプト) | `Capture.Build`: 呼出記録 → compile-db 出力 | T-34 | M | [ ] |
| T-36 | TU マニフェスト(`snapshot/capture/manifest.json`) | `Capture.Manifest`: 往復 + 順序決定性 | T-33 | S | [ ] |
| T-37 | マクロ/条件分岐(-D がAST に効く) | `Capture.Macros`: `#if` 分岐切替の AST 差分 | T-34 | M | [ ] |

### E8 — Backend(永続化)

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-38 | SQLite スキーマ + store v0(defects/snapshots) | `Backend.Store`: in-memory DB 挿入・列表 | T-01 | M | [ ] |
| T-39 | Fingerprint(稳定 ID) | `Backend.Fingerprint`: 再実行/並べ替え安定、loc 変化で変化 | T-38 | M | [ ] |
| T-40 | Snapshot 管理(create/list/compare) | `Backend.Snapshot`: added/fixed 集合 | T-38 | M | [ ] |
| T-41 | Suppression(file/line/checker ルール) | `Backend.Suppress`: hit/miss ペア | T-38 | S | [ ] |
| T-42 | 増分解析(TU content hash → 未変更スキップ) | `Backend.Incremental`: 変更 1 TU のみ再解析 | T-33,T-38 | M | [ ] |
| T-43 | 決定性(10 実行 snapshot ハッシュ一致) | `Backend.Determinism`: ハッシュ列一致 | T-40 | S | [ ] |

### E9 — Reports / CLI

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-44 | JSON レポート | `Report.Json`:字段スキーマ | T-38 | S | [ ] |
| T-45 | SARIF 2.1.0(rule/result + partialFingerprints) | `Report.Sarif`: 構造アサート | T-44 | M | [ ] |
| T-46 | HTML レポート(単一ファイル) | `Report.Html`: id 含む smoke | T-44 | M | [ ] |
| T-47 | `kagami analyze` CLI(fixture dir → レポート) | CLI テスト: 出力ファイル + 終了コード | T-33,T-38 | M | [ ] |
| T-48 | `kagami report` / `snapshot` / `diff` CLI | CLI テスト | T-40,T-44 | M | [ ] |
| T-49 | 終了コード + CI レシピ(quality gate) | gate 終了コード表driven | T-47 | S | [ ] |

### E10 — Dashboard

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-50 | REST API v0(`/api/defects` `/api/snapshots` `/api/rules`) | `Dash.Api`: エンドポイント応答 | T-38 | M | [ ] |
| T-51 | `kagami serve` + 静的ページ(Overview/Defects/…/Rules/Snapshots) | serve smoke: HTTP 200 + データ包含 | T-50 | M | [ ] |
| T-52 | triage 双方向同期(CLI ↔ API 状態ラウンドトリップ) | `Dash.Triage`: 双方向一致 | T-50,T-41 | M | [ ] |

### E11 — Style / OSS Parity(spec 06)

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-53 | unusedVariable / unusedFunction(scan モールでも動作) | fixture: 使用/未使用変数・関数 | T-33 | M | [ ] |
| T-54 | Style パス予算(フル解析 ≥ 5 倍速度) | bench: style-only vs full 速度比 | T-53 | S | [ ] |

### E12 — コーパス / 受入

| ID | タスク | テスト | 依存 | Size | Status |
|---|---|---|---|---|---|
| T-55 | 内部コーパス ≥ 400 件 + 検出率/FP ハーネス | `Corpus.Rate`: 既知ラベル付きコーパスの検出率報告 | T-20…T-32 | M | [ ] |
| T-56 | 受入実行(実 2 プロジェクト ≤ 15 分、増分 ≤ 60 秒) | bench スクリプト + 記録値(roadmap 基準) | 全 | M | [ ] |

**計 56 タスク(S: 24 / M: 32)**。P1 defect チェッカー 15 件(NUL×4 MEM×3 UNINIT×2
BUF×2 INT×2 LOG×2)が E6 にぶら下がる。

## 3. マイルストーン

| M | 範囲 | 終わりの状態(テストで確認) |
|---|---|---|
| M1 コア骨格 | E1–E3(T-01…T-09) | fixture 関数を分析し、def-use/到達事実はテストで固定 |
| M2 エンジン + 初回 checker | E4–E6(T-10…T-32) | **15 checker が fixture で green**、fuzz にも積える |
| M3 Capture + Backend | E7–E8(T-33…T-43) | scan/build 取り込み → DB → snapshot/増分/決定性 |
| M4 Reports + Dashboard | E9–E10(T-44…T-52) | JSON/SARIF/HTML + `kagami analyze/report/serve` + triage 同期 |
| M5 Parity + 受入 | E11–E12(T-53…T-56) | unused 検出、コーパス率、roadmap 受入基準充足 |

## 4. 受入基準トレーサビリティ(roadmap §Phase 1)

| 受入基準 | 担当タスク |
|---|---|
| 1. 実 2 プロジェクト ≤ 15 分 / 増分 ≤ 60 秒 | T-42, T-54, T-56 |
| 2. コーパス ≥ 400 件 検出率 ≥ 75% / FP ≤ 20% | T-55(+ E6 全件) |
| 3. サンプル 3 既知 defect + fingerprint 稳定 | T-39, T-55, T-56 |
| 4. ダッシュボード triage 双方向同期 | T-50, T-51, T-52 |
| 5. 決定性(10 実行ハッシュ一致) | T-36, T-39, T-43 |
| 6. Style パス 5 倍 + unused scan 動作 | T-53, T-54 |

## 5. 進め方の注意(Phase 0 から引き継ぐ教訓)

- **libclang の癖は ADR 0001 に随時追記**(fuzz で発見した 4 件が先例)。
  E4–E6 のエンジン作業でも新癖(記号実行側の libclang 非依存だが、
  frontend 改修が混入するため)は即記録。
- **新エンジンは fuzz ハーネスに載せる**: T-10 以降、`kagami analyze --once <file>`
  を child モードとして `kagami_fuzz` に登録하면、ジェネレータ入力そのまま
  エンジン クラッシュhunt になる(Phase 0 で 4 件発見の実績)。
- **大きい TU は gate する**(sqlite 教訓): 受入・bench は `KAGAMI_FULL_SAMPLES`
  規約に従い、通常 ctest は高速セット。
- タスクを途中で分割したら**この文書に追記**(ID 枝番 `T-20a` 等)して Status 管理を
  単一情報源にする。