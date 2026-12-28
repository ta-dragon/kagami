# Evaluation corpus baseline (T-78, review finding R06)

This is the first accuracy measurement of KAGAMI on cases whose labels did not
come from the tool. The `detection_rate=100.00%, fp_rate=0.00%` recorded for
T-70 is a behaviour-regression value and says nothing about accuracy.

| item | value |
|---|---|
| measured commit | `8f5e474` (engine identical to `9df406d`; only corpus code and cases differ) |
| date | 2026-12-29 |
| build | Debug, VS2022, libclang from LLVM 23.1.5 |
| corpus | `tests/fixtures/p1/corpus_eval`: dev 259 cases, holdout 213 cases, 25 checkers, 134 C++ |
| command | `kagami corpus tests/fixtures/p1/corpus_eval/<split> --jobs 2` |
| P1 target (Recall >= 75%, FDR <= 20%) | **not met** on either split |

## Totals

| split | Recall | FDR | FPR | failed cases |
|---|---|---|---|---|
| dev | 32.33% [24.97, 40.68] (43/133) | 78.61% [72.43, 83.71] (158/201) | 6.98% [3.71, 12.73] (9/129) | 0 |
| holdout | 25.47% [18.14, 34.52] (27/106) | 81.63% [74.60, 87.06] (120/147) | 6.54% [3.20, 12.89] (7/107) | 0 |

Intervals are 95% Wilson intervals. Definitions are in
`src/kagami/analysis/corpus.h`. Per checker there are only 3 to 8 positive cases
in a split, so per-checker intervals are very wide.

FPR is low while FDR is high because FPR only asks whether a checker fired on
its own negative cases. Most false reports come from a checker firing on cases
written for another checker (for example NULL_ARITH on loop increments,
DEAD_ERROR_CHECK and NULL_ASSIGN_THEN_CHECK after an allocation check).

## How the labels were kept independent

1. Cases and labels were written from C/C++ semantics and `docs/spec/03-checkers.md`
   and committed (`4138d16`) before `kagami` was run on any of them.
2. After the first run, two omissions of `allow` lines were fixed (`086b8d8`):
   UNINIT_SCALAR on the line of an uninitialised pointer read, and
   UNUSED_VARIABLE on a write-only static local. No expected defect was added or
   removed. First run (456 cases): dev FDR 79.41% (162/204), holdout 81.56%
   (115/141); Recall and FPR were unchanged by this fix.
3. The integrity tests then found that RESOURCE_LEAK had no cases and that 20
   negatives differed from their positive only in constants (`8f5e474`). The 16
   RESOURCE_LEAK cases were committed before being run. The 20 negatives had
   been scored once before they were rewritten; the new text was chosen from the
   language rules, not from the reports.

## Known limits

- One author (an AI model); no second review yet (`reviewer: pending`).
- The cases are small single files. Real projects will behave differently.
- The only include is `stddef.h`, so system-header noise is hardly measured.
- Scoring is by line. Where a report on another line is defensible (for example
  the loop condition of an off-by-one) it still counts as a miss plus a false
  report.
- Do not tune checkers against the holdout split.

## dev

```
corpus: expected=133 detected=43 missed=90 false_positives=158 reported=201 detection_rate=32.33% fdr=78.61% fpr=6.98% cases=259 failed=0
```

| checker | pos | neg | TP | FN | FP | TN | Recall [95% CI] | FDR [95% CI] | FPR [95% CI] |
|---|---|---|---|---|---|---|---|---|---|
| KGM-BUF-001 | 6 | 6 | 3 | 3 | 0 | 6 | 50.00% [18.76, 81.24] (3/6) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 39.03] (0/6) |
| KGM-BUF-002 | 5 | 5 | 2 | 3 | 0 | 5 | 40.00% [11.76, 76.93] (2/5) | 0.00% [0.00, 65.76] (0/2) | 0.00% [0.00, 43.45] (0/5) |
| KGM-BUF-003 | 5 | 5 | 0 | 5 | 2 | 4 | 0.00% [0.00, 43.45] (0/5) | 100.00% [34.24, 100.00] (2/2) | 20.00% [3.62, 62.45] (1/5) |
| KGM-INT-001 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-002 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-003 | 5 | 5 | 3 | 2 | 1 | 4 | 60.00% [23.07, 88.24] (3/5) | 25.00% [4.56, 69.94] (1/4) | 20.00% [3.62, 62.45] (1/5) |
| KGM-INT-005 | 5 | 5 | 2 | 3 | 0 | 5 | 40.00% [11.76, 76.93] (2/5) | 0.00% [0.00, 65.76] (0/2) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-001 | 6 | 6 | 4 | 2 | 0 | 6 | 66.67% [30.00, 90.32] (4/6) | 0.00% [0.00, 48.99] (0/4) | 0.00% [0.00, 39.03] (0/6) |
| KGM-LOG-002 | 5 | 5 | 0 | 5 | 21 | 5 | 0.00% [0.00, 43.45] (0/5) | 100.00% [84.54, 100.00] (21/21) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-005 | 6 | 6 | 2 | 4 | 0 | 6 | 33.33% [9.68, 70.00] (2/6) | 0.00% [0.00, 65.76] (0/2) | 0.00% [0.00, 39.03] (0/6) |
| KGM-MEM-001 | 7 | 7 | 3 | 5 | 7 | 6 | 37.50% [13.68, 69.43] (3/8) | 70.00% [39.68, 89.22] (7/10) | 14.29% [2.57, 51.31] (1/7) |
| KGM-MEM-002 | 4 | 4 | 1 | 3 | 1 | 3 | 25.00% [4.56, 69.94] (1/4) | 50.00% [9.45, 90.55] (1/2) | 25.00% [4.56, 69.94] (1/4) |
| KGM-MEM-003 | 6 | 6 | 0 | 6 | 0 | 6 | 0.00% [0.00, 39.03] (0/6) | N/A | 0.00% [0.00, 39.03] (0/6) |
| KGM-MEM-004 | 5 | 5 | 2 | 3 | 2 | 5 | 40.00% [11.76, 76.93] (2/5) | 50.00% [15.00, 85.00] (2/4) | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-001 | 6 | 5 | 0 | 6 | 0 | 5 | 0.00% [0.00, 39.03] (0/6) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-002 | 5 | 5 | 0 | 5 | 8 | 5 | 0.00% [0.00, 43.45] (0/5) | 100.00% [67.56, 100.00] (8/8) | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-003 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-004 | 4 | 4 | 0 | 4 | 56 | 4 | 0.00% [0.00, 48.99] (0/4) | 100.00% [93.58, 100.00] (56/56) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-005 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-006 | 4 | 4 | 0 | 4 | 20 | 4 | 0.00% [0.00, 48.99] (0/4) | 100.00% [83.89, 100.00] (20/20) | 0.00% [0.00, 48.99] (0/4) |
| KGM-STY-001 | 6 | 6 | 5 | 1 | 6 | 4 | 83.33% [43.65, 96.99] (5/6) | 54.55% [28.01, 78.73] (6/11) | 33.33% [9.68, 70.00] (2/6) |
| KGM-STY-003 | 5 | 5 | 7 | 0 | 1 | 4 | 100.00% [64.57, 100.00] (7/7) | 12.50% [2.24, 47.09] (1/8) | 20.00% [3.62, 62.45] (1/5) |
| KGM-UNINIT-001 | 6 | 6 | 2 | 4 | 14 | 5 | 33.33% [9.68, 70.00] (2/6) | 87.50% [63.98, 96.50] (14/16) | 16.67% [3.01, 56.35] (1/6) |
| KGM-UNINIT-002 | 5 | 5 | 4 | 1 | 10 | 5 | 80.00% [37.55, 96.38] (4/5) | 71.43% [45.35, 88.28] (10/14) | 0.00% [0.00, 43.45] (0/5) |
| KGM-UNINIT-003 | 5 | 5 | 3 | 2 | 9 | 4 | 60.00% [23.07, 88.24] (3/5) | 75.00% [46.77, 91.11] (9/12) | 20.00% [3.62, 62.45] (1/5) |
| total | 130 | 129 | 43 | 90 | 158 | 120 | 32.33% [24.97, 40.68] (43/133) | 78.61% [72.43, 83.71] (158/201) | 6.98% [3.71, 12.73] (9/129) |

## holdout

```
corpus: expected=106 detected=27 missed=79 false_positives=120 reported=147 detection_rate=25.47% fdr=81.63% fpr=6.54% cases=213 failed=0
```

| checker | pos | neg | TP | FN | FP | TN | Recall [95% CI] | FDR [95% CI] | FPR [95% CI] |
|---|---|---|---|---|---|---|---|---|---|
| KGM-BUF-001 | 4 | 4 | 0 | 4 | 2 | 4 | 0.00% [0.00, 48.99] (0/4) | 100.00% [34.24, 100.00] (2/2) | 0.00% [0.00, 48.99] (0/4) |
| KGM-BUF-002 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-BUF-003 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-INT-001 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-INT-002 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-003 | 4 | 4 | 1 | 3 | 1 | 4 | 25.00% [4.56, 69.94] (1/4) | 50.00% [9.45, 90.55] (1/2) | 0.00% [0.00, 48.99] (0/4) |
| KGM-INT-005 | 4 | 4 | 3 | 1 | 1 | 3 | 75.00% [30.06, 95.44] (3/4) | 25.00% [4.56, 69.94] (1/4) | 25.00% [4.56, 69.94] (1/4) |
| KGM-LOG-001 | 5 | 5 | 3 | 2 | 0 | 5 | 60.00% [23.07, 88.24] (3/5) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-002 | 5 | 5 | 1 | 4 | 21 | 5 | 20.00% [3.62, 62.45] (1/5) | 95.45% [78.20, 99.19] (21/22) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-005 | 4 | 4 | 3 | 1 | 0 | 4 | 75.00% [30.06, 95.44] (3/4) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 48.99] (0/4) |
| KGM-MEM-001 | 5 | 5 | 0 | 5 | 2 | 5 | 0.00% [0.00, 43.45] (0/5) | 100.00% [34.24, 100.00] (2/2) | 0.00% [0.00, 43.45] (0/5) |
| KGM-MEM-002 | 4 | 4 | 1 | 3 | 0 | 4 | 25.00% [4.56, 69.94] (1/4) | 0.00% [0.00, 79.35] (0/1) | 0.00% [0.00, 48.99] (0/4) |
| KGM-MEM-003 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-MEM-004 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-001 | 3 | 4 | 0 | 3 | 0 | 4 | 0.00% [0.00, 56.15] (0/3) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-002 | 5 | 5 | 0 | 5 | 18 | 3 | 0.00% [0.00, 43.45] (0/5) | 100.00% [82.41, 100.00] (18/18) | 40.00% [11.76, 76.93] (2/5) |
| KGM-NUL-003 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-004 | 4 | 4 | 0 | 4 | 15 | 4 | 0.00% [0.00, 48.99] (0/4) | 100.00% [79.61, 100.00] (15/15) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-005 | 4 | 4 | 1 | 3 | 0 | 4 | 25.00% [4.56, 69.94] (1/4) | 0.00% [0.00, 79.35] (0/1) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-006 | 4 | 4 | 0 | 4 | 21 | 4 | 0.00% [0.00, 48.99] (0/4) | 100.00% [84.54, 100.00] (21/21) | 0.00% [0.00, 48.99] (0/4) |
| KGM-STY-001 | 5 | 5 | 4 | 1 | 10 | 4 | 80.00% [37.55, 96.38] (4/5) | 71.43% [45.35, 88.28] (10/14) | 20.00% [3.62, 62.45] (1/5) |
| KGM-STY-003 | 5 | 5 | 5 | 0 | 7 | 3 | 100.00% [56.55, 100.00] (5/5) | 58.33% [31.95, 80.67] (7/12) | 40.00% [11.76, 76.93] (2/5) |
| KGM-UNINIT-001 | 4 | 4 | 1 | 3 | 9 | 4 | 25.00% [4.56, 69.94] (1/4) | 90.00% [59.58, 98.21] (9/10) | 0.00% [0.00, 48.99] (0/4) |
| KGM-UNINIT-002 | 4 | 4 | 2 | 2 | 6 | 4 | 50.00% [15.00, 85.00] (2/4) | 75.00% [40.93, 92.85] (6/8) | 0.00% [0.00, 48.99] (0/4) |
| KGM-UNINIT-003 | 3 | 3 | 2 | 1 | 7 | 2 | 66.67% [20.77, 93.85] (2/3) | 77.78% [45.26, 93.68] (7/9) | 33.33% [6.15, 79.23] (1/3) |
| total | 106 | 107 | 27 | 79 | 120 | 100 | 25.47% [18.14, 34.52] (27/106) | 81.63% [74.60, 87.06] (120/147) | 6.54% [3.20, 12.89] (7/107) |
