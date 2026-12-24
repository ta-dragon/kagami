# 鏡 (KAGAMI) — C/C++ 静的解析ツール 仕様書

## 00. 概要・ポジショニング

| 項目 | 内容 |
|---|---|
| プロダクト名 | **鏡 (KAGAMI)** — C/C++ 静的解析エンジン |
| CLI 実行名 | `kagami` |
| 文書ステータス | Draft 1.0(仕様検討) |
| 制定日 | 2026-12-24 |
| 対象読者 | 開発者、アーキテクト、QA/コンプライアンス担当 |

---

### 1. はじめに

#### 1.1 目的

C/C++ の静的解析ツール **鏡 (KAGAMI)** を構築する。ベンチマークは以下の2つ:

- **Parasoft C/C++test** — ルールベース解析・コーディング標準準拠・コンプライアンスレポートの最有力
- **Black Duck Coverity** — 大規模コードベースを横断する深い欠陥検出(関数間解析)の最高峰

KAGAMI は両者の強みを統合し、**「欠陥検出の深さ」(Coverity 級)と「標準準拠の広さ」(Parasoft 級)を両立**する。

#### 1.2 背景

C/C++ は組み込み・自動車・航空宇宙・医療機器・OS・インフラなど安全・セキュリティクリティカルな領域の中心にあり、以下が求められる:

1. **実行Without実行での欠陥検出** — NULL 逆参照、リーク、use-after-free、バッファオーバーフロー、整数オーバーフロー、テイントによる注入
2. **コーディング標準への準拠** — MISRA C/C++、AUTOSAR C++14、CERT C/C++、CWE、OWASP
3. **大規模コードベースでの実用性** — 数百万行・数百 TU・複数ビルド設定をまたいで解析でき、CI で回せる速さがあること
4. **監査に耐えるレポート** — ルール由来、重大度、根拠パス、トリアージ履歴、_deviation_ 記録

既存の2大プロダクトはそれぞれ「深さ」か「広さ」に強みがあり、片方を犠牲にもう片方を取っている(または両方高い価格で売る)。KAGAMI は open な checker SDK・高速なミドルエンド・CI ファーストな運用でこの隙間を突く。

#### 1.3 コンセプト

> **鏡** — コードベースをそのまま映し、その奥の欠陥まで照らす。

- **全体を映す**: ビルドを傍受してプログラム全体(マルチ TU・ライブラリ境界を跨ぐ)を取り込む
- **根拠を映す**: すべての defect は「なぜそう判定したか」のイベント列(根拠パス)を伴う
- **隠さない**: チェッカーの判定ロジック、ルールと標準の対応、FP/FN の評価指標を公開する

---

### 2. 競合分析

#### 2.1 Parasoft C/C++test(調査サマリ)

| 観点 | 内容 |
|---|---|
| 解析技術 | パターンベース解析、制御フロー/データフロー解析、抽象解釈、メトリクス |
| 検出例 | NULL 逆参照、ゼロ除算、メモリリーク、バッファオーバーフロー、コマンドインジェクション、デッドコード、テイントデータフロー |
| 標準 | MISRA C:2025、MISRA C++:2023、AUTOSAR C++14、CERT C/C++、JSF AV C++、HIC++、CWE、OWASP、DISA ASD STIG |
| カスタムルール | 専用エディタ(スクリプト不要)+ スクリプト拡張 |
| 統合 | Eclipse / Visual Studio / VS Code、CMake / Bazel、CI(Jenkins、GitHub、Azure DevOps)、Docker |
| レポート | HTML / PDF / XML + DTP(ダッシュボード、トレンド、ML による優先度付け) |
| 機能安全 | TÜV SÜD 認証(ISO 26262、IEC 61508、IEC 62304、EN 50128)、Qualification Kit |
| AI | MCP サーバ + エージェントによる自動修正、ML 優先度付け |
| 位置づけ | 単体テスト/カバレッジ/要件トレーサビリティも統合(CT 版あり) |

**強み**: 標準ルールの網羅性、コンプライアンスレポート、カスタムルール、IDE 統合、TÜV 認証。
**弱み**: 関数間解析の深さで Coverity に劣ると一般に言われる(パターン+データフロー+抽象解釈の組み合わせ)、高価格。

#### 2.2 Black Duck Coverity(調査サマリ)

| 観点 | 内容 |
|---|---|
| 解析技術 | 自前フロントエンドでビルドを傍受し、大規模・マルチ TU・マルチライブラリを横断する解析。イベントモデル(根拠列)を持つパスセンシティブ/非センシティブのチェッカー群 |
| 言語 | 22 言語(C/C++/Java/JS/TS/Python/Go/C#/ObjC/Swift/Kotlin/Scala/Ruby/Terraform 等)、200+ フレームワーク |
| 標準 | MISRA、AUTOSAR、ISO 26262、CERT C/C++/Java、DISA STIG、ISO/IEC TS 17961、OWASP Top 10 / Mobile、CWE Top 25、PCI DSS |
| 検出例 | 複雑な欠陥:NULL 逆参照、リーク、UAF、バッファオーバーフロー、整数問題、テイント(注入系)を複数ファイル・ライブラリに跨いで検出 |
| 運用 | cov-build/cov-analyze 系 CLI、SCM 統合、CI 自動スキャン、Code Sight(IDE)、Web UI(Connect)でのトリアージ・レビュー管理 |
| 位置づけ | SAST エンジン。Polaris プラットフォーム(SaaS)の心臓部 |

**強み**: 解析の深さ(関数間)、大規模スキャンの実績、低 FP、トリアージ/レビュー管理。
**弱み**: ルール(標準)の広さとカスタムルール編集では Parasoft に劣る、C/C++ 特化の deepest な組み込み向けレポートは Parasoft 側、価格・ライセンス。

#### 2.3 OSS ベンチマーク:clang-tidy と cppcheck

商用 2 ツール besides、オープンソースの 2 つも事実上のベンチマーク:

| ツール | 本質 | 強み | 弱み |
|---|---|---|---|
| **clang-tidy** | Clang ベースのスタイル/モダナイズ/bugprone/performance チェック + 自動修正 | 設定エコシステム(`.clang-tidy`、階層設定、HeaderFilterRegex)、`-fix`/`--export-fixes` による自動修正、modernize/readability/performance の網羅 | 深い欠陥検出は Clang Static Analyzer 統合に依存、DB/triage なし、diff 対応は外部スクリプト |
| **cppcheck** | ビルド非依存の軽量解析 + スタイル/未使用 + 値解析 + suppression + ライブラリ挙動モデル(.cfg) | build 非依存、未使用関数検出、`--check-level`、`.cfg` ライブラリ、Addon(Python)、premium MISRA | 精度(FP)、テンプレート/C++ の深さ、fix なし、単一プロセスの valueFlow |

**KAGAMI の統合方針**: 両者の機能を STY(スタイル)/MOD(モダナイズ+fix-it)/PRF(性能)/CG/PRT カタログ、Library Model、Check Level、diff-aware、階層設定として単一エンジン・単一 DB・単一レポートに統合する(詳細: `06-oss-parity.md`)。

#### 2.4 KAGAMI のポジショニング

| 軸 | Parasoft | Coverity | **KAGAMI(狙い)** |
|---|---|---|---|
| 欠陥検出の深さ(関数間) | ○ | ◎ | **◎**(自作ミドルエンドで初めから関数間) |
| 標準ルールの広さ | ◎ | ○ | **○**(Phase 2-3 で主要標準の自動判定サブセット) |
| カスタムルール | ◎(GUI エディタ) | △ | **◎**(宣言的 YAML + C++ plugin SDK、公開) |
| 大規模スキャン性能 | ○ | ◎ | **◎**(並列パイプライン + 増分解析を設計目标) |
| 増分解析/差分スキャン | ○ | ◎ | **◎**(dirty TU 単位 + 影響範囲再計算) |
| レポート/ダッシュボード | ◎(DTP) | ○(Connect) | **○**(HTML/SARIF/JSON + 内蔵 Web ダッシュボード) |
| トリアージ/欠陥管理 | ○ | ◎ | **○**(状態管理・suppression・deviation・baseline) |
| 単体テスト/カバレッジ | ◎ | — | **—**(対象外。将来検討) |
| 言語数 | C/C++ | 22 | **C/C++**(Phase 3 以降で拡張) |
| スタイル/モダナイズ/自動修正 | ○(カスタムルール) | — | **◎**(STY/MOD + fix-it) |
| ライブラリ挙動モデル/Check level | ○ | ○ | **◎**(Library Model + 3 レベル) |
| 価格/ライセンス | -commercial | -commercial | 未定(開発は OSS 想定的) |

> OSS ベンチマーク(clang-tidy/cppcheck)との Parity 評価は `06-oss-parity.md` §15。

#### 2.5 意図的に対象外とするもの(v1)

- 単体テスト自動生成・コードカバレッジ・要件トレーサビリティ(Parasoft CT 領域)
- SCA(OSS ライブラリ/ライセンス解析)
- DAST / ファジング / ランタイム解析
- C/C++ 以外の言語(将来の検討対象)
- SaaS マルチテナント(ローカル/自己ホスト運用を先行)

---

### 3. ゴール(成功基準)

| # | ゴール | 指標 |
|---|---|---|
| G1 | Coverity 級の欠陥検出深さ | 内部既知バグコーパス(約 1,200 件、Juliet/SAMATE + OSS 実バグ)で Phase 1 チェッカー対象の検出率 ≥ 85%、FP 率 ≤ 15% |
| G2 | Parasoft 級の標準準拠 | Phase 2: MISRA C:2012 + CERT C の自動判定可能ルールの ≥ 70% を実装。Phase 3 で MISRA C++:2023 / AUTOSAR C++14 に対応 |
| G3 | 大規模での実用性 | 100 万行・16 コアでフル解析 ≤ 15 分、増分(単一ファイル変更)≤ 60 秒 |
| G4 | 監査に耐える出力 | 全 defect に根拠イベント列・ルール由来(CWE/標準ルール番号)・状態管理。SARIF 2.1.0 出力 |
| G5 | 開発者ワークフロー | CI 5 种(GitHub Actions、Jenkins、Azure DevOps、GitLab CI、ローカル CLI)で公式レシピ提供、quality gate でマージゲート可能 |
| G6 | OSS Parity(clang-tidy/cppcheck) | スタイル/未使用/モダナイズ+自動修正/性能チェック/ライブラリ挙動モデル/Check level を単一ツールで提供。OSS Parity ベンチマーク(共有区分の検出重複率 ≥ 80%、fix 成功率 ≥ 95%)で定量評価 |

---

### 4. 用語集

| 用語 | 定義 |
|---|---|
| **Capture(取り込み)** | ビルドを傍受し、コンパイル単位の記録(コマンドライン、インクルード、マクロ定義)をスナップショットに保存する処理 |
| **Snapshot(スナップショット)** | 1 回分の取り込み+解析結果一式。解析の最小管理単位 |
| **Checker(チェッカー)** | 欠陥またはルールを判定する解析器。Defect Checker と Rule Checker の 2 種 |
| **Rule(ルール)** | コーディング標準等の 1 件(例: MISRA C:2012 R11.4)。Rule Checker が判定 |
| **Rule Pack** | ルールの集合(例: MISRA C:2012、CERT C) |
| **Defect(欠陥)** | Checker が検出した問題实例。安定 ID(fingerprint)でスナップショット間をまたいで同一視 |
| **Event(イベント)** | Defect を構成する根拠の 1 点(代入・呼び出し・分岐・解放など)。Event 列が「根拠パス」 |
| **Integrity Level(整合度)** | 「その判定が真欠陥である確信度」1–4(4 が最高)。イベントの重み付けで算出 |
| **Impact(影響)** | 「真だった場合の深刻度」High / Medium / Low |
| **State(状態)** | triage 状態: New / Confirmed / False Positive / Fixed / Deferred / Suppressed |
| **Suppression** | 検出の抑止(ファイル/関数/チェッカー/表現式単位の除外) |
| **Deviation** | 標準ルール遵守の例外記録(根拠・承認者・期限付き)。MISRA 運用に準拠 |
| **Baseline** | 既知 defect のスナップショット。差分評価(新規のみ gate にかける等)の基準 |
| **Quality Gate** | ポリシーによる合否判定(例: 新規 High defect が 0 件) |
| **Taint(テイント)** | 信頼できないデータの流れ。source(入口)から sink(危険な消費点)への経路を追跡 |
| **Summary(要約)** | 関数間解析で関数の入出力効果を抽象化したもの。再探索を省略して再利用 |
| **FP / FN** | 偽陽性(誤検出)/ 偽陰性(見逃し) |
| **Style Check** | スタイル/保守性チェック(未使用、冗長、命名、変換等)。clang-tidy readability / cppcheck style 相当 |
| **Modernize** | 最新 C++ 慣習への更新チェック(use-nullptr 等)+ 自動修正 |
| **Fix-it** | チェッカーが出力する修正候補(テキスト編集)。`kagami fix` で適用 |
| **Enable Group** | チェッカーの論理グループ(`style`、`modernize`、`security` 等)の一括有効化単位 |
| **Check Level** | 解析深度の予算プロファイル(fast / normal / exhaustive) |
| **Library Model** | 標準/サードパーティ関数の挙動定義(format strings、メモリ所有権、taint 役割等) |
| **Platform Profile** | ターゲットごとの型幅・sizeof・API 可否の定義(win32/win64/unix64/arm64 等) |
| **Diff-aware** | 変更行(diff hunk)に位置する defect のみ報告するモード(PR gate 向け) |
| **Header Filter** | 報告対象ヘッダを TU 一致 regex でfiltering する設定 |

---

### 5. 仕様書索引

| ファイル | 内容 |
|---|---|
| `00-overview.md` | 本ファイル: 概要・競合分析・ゴール・用語 |
| `01-requirements.md` | 機能要件(FR)・非機能要件(NFR) |
| `02-architecture.md` | アーキテクチャ: Capture / Frontend / ミドルエンド / エンジン / バックエンド / 並列モデル |
| `03-checkers.md` | チェッカー カタログ(欠陥・標準・テイント・カスタムルール・メトリクス) |
| `04-interfaces.md` | CLI・設定ファイル・レポート形式・SARIF・ダッシュボード API・保存レイアウト |
| `05-roadmap.md` | Phase 0–4 のロードマップ・ベンチマーク・リスク・未決事項 |
| `06-oss-parity.md` | OSS Parity:clang-tidy / cppcheck 同等機能(スタイル・fix-it・Library Model・Check level・diff-aware 等) |