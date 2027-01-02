# KAGAMI — Phase 1 handoff

## 現在の位置 (2027-01-03)

- Phase 1 の T-01…T-71 は完了。レビュー([docs/review/0001-phase1-review.md](docs/review/0001-phase1-review.md))の P0 は修正済み。T-78b の判定: P1 の目標(Recall 75%・FDR 20%)は評価用で **未達**(Recall 69.44%、FDR 9.64%)。
- いまは **外部ベンチマークで検出率を上げる作業**(0003 の E14、T-84 以降)。やり方・守る規則・基準値は [docs/impl/0004-external-benchmarks.md](docs/impl/0004-external-benchmarks.md)。
- 作業ブランチは `phase1-review-fixes`(GitHub の ta-dragon/kagami へ push 済み)。`backup/*` と `refs/original` は push しない。
- タスク Status の単一情報源は [docs/impl/0003-phase1-task-breakdown.md](docs/impl/0003-phase1-task-breakdown.md)。タスクを追記してから着手する。
- 取り込み済み: T-84〜T-105(83 checker)。推移の表は 0004 の Progress、全スイートの最新値は 0004 の「All suites after the second round」。
- **課題:** 実在の脆弱性(SecVulEval)は調整用で 9→21 件に増えたが、評価用は 7/418 のまま。個々の見逃しから作った規則は一般化していない。
- T-106(見逃し 195 件の原因調べと、エンジンの停止箇所の集計)は完了。T-107〜T-111 は取り込み済み(調整用 21→30/387、うち「check」側は 8→9)。次は T-112(仮の入力)→ 全スイートの測り直し(評価用の SecVulEval を含む)。規則は調整用の「make」側から作り、「check」側で検出が増えるかで採否を決める。測定の分担(サブエージェントは関係するスイートだけ、全測定と全テストは取り込み時に 1 回)は 0004 の「Who measures what」。

## Phase 1 の確定記録

| 項目 | Phase 1 の引継ぎ値 |
|---|---|
| checker / corpus | 25 checker（defect 23＋unused pair）。T-70 の 400 cases / 1,837 labels で `detection_rate=100.00%`、`fp_rate=0.00%`。**これは挙動の回帰テストの値で、精度ではない**(T-78/R06)。独立コーパスの実測は [docs/impl/corpus-eval-baseline.md](docs/impl/corpus-eval-baseline.md)(2027-01-02 の評価用は Recall 69.44%・FDR 9.64% で、P1 目標は未達)。 |
| 通常テスト | `ctest --test-dir build -C Debug -E sqlite --output-on-failure` → Phase 1 完了時は 534/534、2027-01-03 は Windows 2350/2350・Linux 2332/2332(Windows の差 18 件は手元だけにある `samples/external` のテスト)。 |
| 実プロジェクト bench | [docs/impl/acceptance-t71.csv](docs/impl/acceptance-t71.csv) を参照。zlib: full **37320 ms** / incremental **77 ms**、cJSON: full **2147 ms** / incremental **34 ms**。両行とも `full_pass=true, incremental_pass=true`。 |
| roadmap の上限 | full **900000 ms（15 分）**、単一ファイル incremental **60000 ms（60 秒）**。 |
| sqlite | 通常 ctest は `-E sqlite`。`sqlite3.c` は `KAGAMI_FULL_SAMPLES=1` で gate する。 |

## Phase 2 への引継ぎ注意

- **増分は T-53 v0 の content-hash work list だけ**。`incrementalScan` は changed/unchanged の path を返すが、frontend の再解析・dependency tracking・command/flag capture はまだない。実際の再解析を Phase 2 の残課題として引き継ぐ。
- 記録値は `tools/acceptance-bench.ps1` の Debug / default `-Jobs 1` の v0 受入記録。16コア・100万行級の roadmap KPI をそのまま証明した値ではない。
- Phase 2 の対象は roadmap の interprocedural / taint / MISRA / CERT / AUTOSAR / gate / metrics / baseline。詳細は [docs/spec/05-roadmap.md](docs/spec/05-roadmap.md) の Phase 2 を読む。

## 参照先（必要なときに読む）

- タスク一覧・Status: [docs/impl/0003-phase1-task-breakdown.md](docs/impl/0003-phase1-task-breakdown.md)
- 性能 KPI: [docs/spec/05-roadmap.md](docs/spec/05-roadmap.md#32-性能-kpi)
- 実計測の記録: [docs/impl/acceptance-t71.csv](docs/impl/acceptance-t71.csv)
- bench スクリプト: [tools/acceptance-bench.ps1](tools/acceptance-bench.ps1)
