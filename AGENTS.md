# KAGAMI — Phase 1 handoff

## 現在の位置 (2026-12-29)

- Phase 1 の **T-01…T-71 はすべて `[x]`**。M1–M5 の受入も完了している。
- 次は **Phase 2：関数間・テイント・標準準拠**。Phase 1 の受入値を壊さずに進める。
- タスク Status の単一情報源は [docs/impl/0003-phase1-task-breakdown.md](docs/impl/0003-phase1-task-breakdown.md)。Phase 2 のタスクを追記してから着手する。

## Phase 1 の確定記録

| 項目 | Phase 1 の引継ぎ値 |
|---|---|
| checker / corpus | 25 checker（defect 23＋unused pair）。T-70 の 400 cases / 1,837 labels で `detection_rate=100.00%`、`fp_rate=0.00%`。**これは挙動の回帰テストの値で、精度ではない**(T-78/R06)。独立コーパスの実測は [docs/impl/corpus-eval-baseline.md](docs/impl/corpus-eval-baseline.md)(P1 目標は未達)。 |
| 通常テスト | `ctest --test-dir build -C Debug -E sqlite --output-on-failure` → **534/534 passed**。ログは `C:\Users\tatsu\AppData\Local\Temp\opencode\t71-ctest.log`。 |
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
