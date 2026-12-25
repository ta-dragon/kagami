# 鏡 (KAGAMI) 仕様書 — 05. ロードマップ

Phase 0–4 の提供順・受入基準・ベンチマーク・リスクを定義する。

---

## 1. フェーズ概要

| Phase | テーマ | 規模感 | 目印 |
|---|---|---|---|
| **P0** | 基盤・spike | 4–6 週間 | Clang 埋め込みが動く、1 ファイル解析 |
| **P1** | MVP(Coverity 型欠陥検出 + CLI/HTML/SARIF/ダッシュボード) | 4–6 か月 | 実プロジェクト 2 本で完走し価値が出る |
| **P2** | 関数間・テイント・標準準拠(MISRA core/CERT core)・gate | 4–6 か月 | CI ゲートが現実的に回る |
| **P3** | 深掘り(並行・C++ 語義・標準フル・VS Code) | 6 か月 | 競合対比で「劣らない」に届く |
| **P4** | 監査・エンタープライズ(認証キット、AI 支援、分散) | 継続 | コンプライアンス販売まで |

---

## 2. Phase 詳細

### Phase 0 — 基盤・spike(4–6 週間)

**目的**: 技術リスクの排除。

|  Deliverable | 内容 |
|---|---|
| リポジトリ雛形 | CMake、C++20、依存.pin(LLVM 19.x、SQLite)、CI(GTest + lint) |
| Clang 埋め込み spike | `kagami parse <file>` で AST→TU-IR 最低限 lowering、CFG 出力 |
| IR 定義 v0 | 式/文/型/宣言、SourcePos 逆参照 |
| 解析 spike | `kagami_fuzz`(supervisor/child + coverage feedback、ADR 0002)で TU 解析を 1 時間 fuzz(クラッシュ 0 目標) |

**受入基準**: サンプル 5 プロジェクト(zlib、sqlite 部分、cJSON、自作、壊しコード)で TU 解析が完走。`kagami parse` が IR/CFG をダンプできる。→ **充足**(`tools/fetch-samples.ps1` + `tests/samples_test.cpp`、fuzz 5 分セッション 14,450 入力 crash 0)。

### Phase 1 — MVP(4–6 か月)

**目的**: 「鏡を映す」初回公開。Coverity 型欠陥検出 + 実用的な運用基盤。

> **作業分割**: 56 小タスク(テスト先行・1 タスク = 1 コミット、S/M サイズ規約、
> fixture 規約、マイルストーン M1–M5)→ [docs/impl/0003](../impl/0003-phase1-task-breakdown.md)

| Deliverable | 内容 |
|---|---|
| Capture | `kagami build`(ラッパ+フック)、compile-db、scan、TU マニフェスト |
| Frontend | error recovery、TU 診断、マクロ/条件分岐処理 |
| Mid-end | 記号表、CFG、SSA、データフローフレームワーク(§02 §3) |
| Engines | 記号実行(パス上限・状態マージ)、値域/オーバーフロー、メモリモデル、未初期化 |
| Checkers | KGM-NUL/MEM/BUF/INT/UNINIT/LOG の基本 約 25 チェッカー(§03 §2) |
| Backend | SQLite DB、fingerprint、snapshot 管理、増分解析、状態管理、suppression |
| Reports | HTML・JSON・SARIF 2.1.0 |
| Dashboard | Overview/Defects/Defect 詳細/Rules/Snapshots、REST API、triage 双方向同期 |
| CLI | §04 の全コマンド(analyze/report/serve/snapshot/diff/triage/rules/config) |
| CI | 終了コード、GitHub Actions レシピ、SARIF アップロード |

**受入基準**:

1. 実プロジェクト 2 本(10 万行級・C と C++ 各 1)でフル解析 ≤ 15 分、増分 ≤ 60 秒。
2. 内部コーパス(≥ 400 件、P1 対象)検出率 ≥ 75%、FP ≤ 20%(P1 時点目標、P2 で 85%/15%)。
3. サンプル 3 プロジェクトで既知 defect がすべて検出され、fingerprint が安定(回帰テスト)。
4. ダッシュボードで triage が CLI と双方向同期。
5. 決定性: 10 回実行で snapshot ハッシュ一致。
6. スタイルパス: サンプル 3 プロジェクトで ≥ フル解析の 5 倍速度、未使用検出(unusedVariable/unusedFunction)が scan モード(ビルド非依存)でも動作。

### Phase 2 — 関数間・テイント・標準(4–6 か月)

| Deliverable | 内容 |
|---|---|
| 関数間 | リンクグラフ、呼び出しグラフ(VTA ライト)、関数要約、要約永続化 |
| Engines | テイントエンジン(source/sink/sanitizer YAML)、リソース、MSVC フロントエンド |
| Checkers | KGM-MEM 強化(RESOURCE/INVALID_FREE/DELETE_MISMATCH…)、BUF 強化、INT 強化、API 誤用、CXX 一部、TNT-001/002/003/005 |
| Rules | MISRA C:2012 core(自動 ≥ 100 ルール)、CERT C core、CWE マッピング、deviation 運用 |
| カスタムルール | YAML 宣言的ルール + C++ plugin SDK v1(公開) |
| Gate/CI | quality gate、Jenkins/Azure/GitLab レシピ、`kagami gate` |
| Metrics | 全メトリクス + top-N リスク |
| Baseline | baseline 管理・drift・gate 評価 |

**受入基準**: 100 万行 monorepo(500 TU)で完走 ≤ 20 分。MISRA core 準拠レポート(自動/補助/手動内訳)が出力。YAML ルール 1 本が実プロジェクトで検出。Parity コーパスで `kagami fix --verify` の fix 成功率 ≥ 95%。strcpy(sink)/getenv(source)/malloc(allocates)の Library Model がテイント/リーク検出に影響。

### Phase 3 — 深掘り(6 か月)

| Deliverable | 内容 |
|---|---|
| 並行解析 | KGM-CONC-001..004、pthread/std thread/Win32 モデル |
| C++ 語義 | KGM-CXX 全 chk、RAII/所有権の精度向上 |
| LOG 完全 | LOG-008..011 等 |
| Rules | MISRA C:2023、MISRA C++:2023、AUTOSAR C++14、CERT 完全、CWE Top25 完全 |
| VS Code 拡張 | compile_commands 連携、problem matcher、quick fix(LSP 基盤) |
| 監査レポート | Pack 別準拠レポート、deviation 証跡、ツール証明資料 |
| 性能 | 1,000 万行/5,000 TU 対応(NFR-SCALE)、ディスク最適化 |

**受入基準**: AUTOSAR C++14 サンプルでレポート完成。1,000 万行 monorepo 完走。VS Code で 5 秒以内の incremental 表示。

### Phase 4 — 監査・エンタープライズ(継続)

| Deliverable | 内容 |
|---|---|
| 認証支援 | Qualification Kit 相当(既知の制限・検証手順・文書) |
| AI 支援 | MCP サーバ + LLM による修正提案(Parasoft 対抗)、優先度 ML |
| 分散 | リモートワーカー(大規模 CI) |
| 言語拡張 | 検討(Objective-C 等) |
| FP/FN 改善 | コーパス拡張、checker 調整、継続評価 |

---

### 2.5 OSS Parity 機能の配置(clang-tidy / cppcheck)

詳細: `06-oss-parity.md`。

| Phase | OSS Parity 機能 |
|---|---|
| P1 | Style エンジン(Token/AST 層)、STY コア約 15(未使用/冗長/変換/インクルード)、enable groups、unusedFunction(全体到達性)、missingInclude、inline suppression(begin/end) |
| P2 | 命名規則+マジックナンバー、MOD + fix-it v1(fix 可能 ≥ 15、`kagami fix`)、Library Model(組み込み+YAML)、Check Level(fast/normal/exhaustive)、diff-aware、階層設定(`.kagami.yaml`)+pathFilters、warningsAsErrors |
| P3 | PRF 群、CG サブセット、PRT + Platform Profile、headerFilter、cppcheck `.cfg` import、STY 完全(constness/システム include) |
| P4 | Lua スクリプトルール(cppcheck addon 対抗)、Parity ベンチマーク自動化、JSF-AV/HIC++/DISA |

---

## 3. ベンチマーク

### 3.1 コーパス

| コーパス | 用途 | 規模 |
|---|---|---|
| 内部既知バグコーパス | 検出率/FP の定量評価(回帰) | ≥ 1,200 件(P1: 400 件) |
| Juliet/SAMATE | CWE マッピング・既知バグ | 公式 65,000+ 件(サブセット) |
| OSS 実バグ | 実運用相当(コミット範囲で既知 defect) | sqlite, zlib, libpng, cJSON, redis 等 |
| 大規模 | 性能 | 100 万行 / 1,000 万行 monorepo 合成 |
| OSS Parity | clang-tidy/cppcheck との検出重複率・ノイズ・fix 成功率 | 内部コーパス + OSS 実コード(zlib、cJSON、sqlite/redis 部分) |

- 内部コーパスは「バグ注入+実バグ」のハイブリッド。注入には自動生成器を使う。
- 評価は Phase ごとに自動実行(CI)、レポートに検出率/FP/性能を記録。

### 3.2 性能 KPI

| KPI | P1 | P2 | P3 |
|---|---|---|---|
| フル解析(100 万行・16 コア) | ≤ 15 分 | ≤ 12 分 | ≤ 10 分 |
| 増分(単一ファイル変更) | ≤ 60 秒 | ≤ 45 秒 | ≤ 30 秒 |
| 大規模(1,000 万行) | — | 完走する | ≤ 60 分 |
| ピークメモリ(16 コア) | ≤ 24 GB | ≤ 20 GB | ≤ 16 GB |
| 検出率(内部コーパス) | ≥ 75% | ≥ 85% | ≥ 90% |
| FP 率 | ≤ 20% | ≤ 15% | ≤ 12% |
| スタイルパス速度 | ≥ フル解析の 5 倍 | ≥ 5 倍 | ≥ 5 倍 |
| Fix 成功率(Parity コーパス) | — | ≥ 95% | ≥ 97% |
| OSS Parity 検出重複率 | — | ≥ 80% | ≥ 85% |

---

## 4. リスクと対策

| # | リスク | 影響 | 対策 |
|---|---|---|---|
| R1 | Clang 埋め込みの複雑さ(TU 分離・PCH・診断) | P0 遅延 | P0 spike で早期検証、`CompilerInstance` 分離、TU ごとに安全に |
| R2 | マクロヘビーなコード(組み込み)で部分解析が増える | 検出率低下 | 展開候補記録 + lint フォールバック、diagnostics 集計で可視化 |
| R3 | MSVC 互換(独自拡張・MSVC 語義) | Windows 対応遅延 | P2 まで Clang/MinGW ファースト、MSVC は P2 で本格化 |
| R4 | 関数間解析の爆発(経路数) | 性能/精度 | 要約固定点 + 反復上限 + 経路予算、VTA ライトに絞る |
| R5 | FP の制御(低品質レポート化) | 採用阻害 | integrity 下限、コーパス回帰、checker ごとの FP パターン文書化 |
| R6 | ダッシュボードのスコープ creep(P1) | P1 遅延 | P1 は最小ページのみ(§04 §6)、高度機能は P2+ |
| R7 | Fingerprint の不安定さ(同一 defect の分裂) | 差分/triage 崩壊 | 正規化イベント列の設計+コーパス回帰テスト |
| R8 | Clang ライブラリ sizedependency | バイナリ/配布 | ピン+再ビルド、配布は自己完結バンドル |
| R9 | 単一開発者的リソース | 全体遅延 | Phase 0–1 を「動く価値」に絞り、P2 で関数間・ルールに集中 |
| R10 | Fix-it によるソース破損 | 信頼失墜 | AST レベル編集のみ・衝突検出・`--verify`・dry-run 既定・fix 成功率 KPI(§3) |
| R11 | スタイルチェックのノイズ(報告水増し) | 採用阻害 | 既定 groups/impact=Low、gate はオプトイン、pathFilters、Parity ノイズ評価(06 §15) |
| R12 | Library Model の保守負担 | 精度劣化 | 組み込みの版管理、`.cfg` import、`kagami libs validate`、コミュニティモデル |

---

## 5. 未決事項(Open Issues)

| # | 項目 | 状況 |
|---|---|---|
| O1 | ライセンス/配布形態(ツール本体・checker SDK・LLVM 静的リンク) | Phase 1 前に決定。LLVM は Apache 2.0 with exceptions で静的リンク可 |
| O2 | MSVC フロントエンドの方式(Clang-cl vs 独自 MSVC parser 併用) | P2 で spike |
| O3 | 分散解析の方式(リモートワーカー vs チャンク分割) | P3–P4 |
| O4 | ダッシュボードの SPA フレームワーク(静的構築 vs Node) | P1 着手時 |
| O5 | C++23 モジュールの扱い(2026 年時点の Clang 対応) | 調査して P3 に反映 |
| O6 | 既存 compile DB(Bear/compiledb)との相性テスト | P1 受入に含む |
| O7 | 他言語(Coverity 22 言語)への拡張 timing | P4 以降 |
| O8 | Frontend backend: Phase 0 spike = libclang C API(インストーラ LLVM に完全 C++ ライブラリなし)。ASTConsumer backend は開発ライブラリ入手時 | 決定済: `docs/impl/0001` |

---

## 6. マイルストーン(概算)

```
2026-12  仕様確定(本ドキュメント)
2027-01  P0 開始 ─ Clang spike
2027-02  P0 完了 → P1 開始
2027-05  P1 α(内部 2 プロジェクト)
2027-07  P1 完成(MVP 公開)
2027-08  P2 開始(関数間・テイント)
2027-11  P2 完成(標準 core・gate)
2028-01  P3 開始(深掘り・VS Code)
2028-07  P3 完成
2028-08  P4 開始(監査・AI)
```

(期間は 2–3 名規模の概算。1 名なら各 Phase を約 1.7 倍に読む。)