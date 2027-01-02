# Evaluation corpus (T-78 / T-78a / T-78b, review finding R06)

Accuracy of KAGAMI on cases whose labels did not come from the tool. The
`detection_rate=100.00%, fp_rate=0.00%` recorded for T-70 is a
behaviour-regression value and says nothing about accuracy.

## Judgement of the P1 target (T-78b, 2027-01-02, commit `6ba4e54`)

Target: Recall >= 75% and FDR <= 20%. **Not met**: the holdout half misses the
recall. The false discovery rate is met on both halves.

| split | Recall | FDR | FPR | target |
|---|---|---|---|---|
| dev | 86.57% [79.76, 91.33] (116/134) | 0.85% [0.15, 4.68] (1/117) | 0.00% (0/129) | met |
| holdout | 69.44% [60.21, 77.34] (75/108) | 9.64% [4.97, 17.88] (8/83) | 0.93% (1/107) | recall not met |

Before (`d78d3bf`): dev 43.28% / 74.22%, holdout 30.56% / 78.71%. Labels and
definitions are unchanged since; debug build, `kagami corpus <split> --jobs 2`.

What limits this judgement:

- The gap between the halves (87% and 69%) says that the checkers fit the dev
  cases better than unseen ones. Only the holdout value counts as a measure.
- The holdout half was not completely untouched: the children that did T-80, T-80a
  and T-80b each printed its table per checker once. They saw totals per checker,
  not cases. In this measurement only the totals were looked at.
- No human has reviewed a label, and the author, the reviewer and the developer of
  the checkers are AI models of the same family.
- T-94 added two false positives on the holdout half when its checkers came in.
- Small single files. On real code recall is far lower, see
  [0004](0004-external-benchmarks.md).

dev per checker:

| checker | pos | neg | TP | FN | FP | TN | Recall [95% CI] | FDR [95% CI] | FPR [95% CI] |
|---|---|---|---|---|---|---|---|---|---|
| KGM-BUF-001 | 6 | 6 | 6 | 0 | 0 | 6 | 100.00% [60.97, 100.00] (6/6) | 0.00% [0.00, 39.03] (0/6) | 0.00% [0.00, 39.03] (0/6) |
| KGM-BUF-002 | 5 | 5 | 5 | 0 | 0 | 5 | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 43.45] (0/5) |
| KGM-BUF-003 | 5 | 5 | 1 | 4 | 0 | 5 | 20.00% [3.62, 62.45] (1/5) | 0.00% [0.00, 79.35] (0/1) | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-001 | 5 | 5 | 5 | 0 | 0 | 5 | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-002 | 5 | 5 | 4 | 1 | 0 | 5 | 80.00% [37.55, 96.38] (4/5) | 0.00% [0.00, 48.99] (0/4) | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-003 | 5 | 5 | 3 | 2 | 0 | 5 | 60.00% [23.07, 88.24] (3/5) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-005 | 5 | 5 | 4 | 1 | 0 | 5 | 80.00% [37.55, 96.38] (4/5) | 0.00% [0.00, 48.99] (0/4) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-001 | 6 | 6 | 5 | 1 | 0 | 6 | 83.33% [43.65, 96.99] (5/6) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 39.03] (0/6) |
| KGM-LOG-002 | 5 | 5 | 5 | 0 | 0 | 5 | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-005 | 6 | 6 | 2 | 4 | 0 | 6 | 33.33% [9.68, 70.00] (2/6) | 0.00% [0.00, 65.76] (0/2) | 0.00% [0.00, 39.03] (0/6) |
| KGM-MEM-001 | 7 | 7 | 8 | 0 | 0 | 7 | 100.00% [67.56, 100.00] (8/8) | 0.00% [0.00, 32.44] (0/8) | 0.00% [0.00, 35.43] (0/7) |
| KGM-MEM-002 | 4 | 4 | 4 | 0 | 0 | 4 | 100.00% [51.01, 100.00] (4/4) | 0.00% [0.00, 48.99] (0/4) | 0.00% [0.00, 48.99] (0/4) |
| KGM-MEM-003 | 6 | 6 | 5 | 1 | 0 | 6 | 83.33% [43.65, 96.99] (5/6) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 39.03] (0/6) |
| KGM-MEM-004 | 5 | 5 | 5 | 0 | 0 | 5 | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 43.45] (0/5) |
| KGM-MEM-007 | 0 | 0 | 0 | 0 | 1 | 0 | N/A | 100.00% [20.65, 100.00] (1/1) | N/A |
| KGM-NUL-001 | 6 | 5 | 6 | 0 | 0 | 5 | 100.00% [60.97, 100.00] (6/6) | 0.00% [0.00, 39.03] (0/6) | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-002 | 5 | 5 | 5 | 0 | 0 | 5 | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-003 | 5 | 5 | 3 | 2 | 0 | 5 | 60.00% [23.07, 88.24] (3/5) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-004 | 4 | 4 | 3 | 1 | 0 | 4 | 75.00% [30.06, 95.44] (3/4) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-005 | 4 | 4 | 4 | 0 | 0 | 4 | 100.00% [51.01, 100.00] (4/4) | 0.00% [0.00, 48.99] (0/4) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-006 | 4 | 4 | 3 | 1 | 0 | 4 | 75.00% [30.06, 95.44] (3/4) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 48.99] (0/4) |
| KGM-STY-001 | 6 | 6 | 7 | 0 | 0 | 6 | 100.00% [64.57, 100.00] (7/7) | 0.00% [0.00, 35.43] (0/7) | 0.00% [0.00, 39.03] (0/6) |
| KGM-STY-003 | 5 | 5 | 7 | 0 | 0 | 5 | 100.00% [64.57, 100.00] (7/7) | 0.00% [0.00, 35.43] (0/7) | 0.00% [0.00, 43.45] (0/5) |
| KGM-UNINIT-001 | 6 | 6 | 6 | 0 | 0 | 6 | 100.00% [60.97, 100.00] (6/6) | 0.00% [0.00, 39.03] (0/6) | 0.00% [0.00, 39.03] (0/6) |
| KGM-UNINIT-002 | 5 | 5 | 5 | 0 | 0 | 5 | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 43.45] (0/5) |
| KGM-UNINIT-003 | 5 | 5 | 5 | 0 | 0 | 5 | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) | 0.00% [0.00, 43.45] (0/5) |
| total | 130 | 129 | 116 | 18 | 1 | 129 | 86.57% [79.76, 91.33] (116/134) | 0.85% [0.15, 4.68] (1/117) | 0.00% [0.00, 2.89] (0/129) |

# First baseline (T-78a, 2026-12-29)

| item | value |
|---|---|
| measured commit | `d78d3bf` (labels after the T-78a second pass) |
| date | 2026-12-29 |
| build | Debug, VS2022 |
| corpus | `tests/fixtures/p1/corpus_eval`: dev 259 cases, holdout 213 cases, 25 checkers, 134 C++ |
| command | `kagami corpus tests/fixtures/p1/corpus_eval/<split> --jobs 2` |
| P1 target (Recall >= 75%, FDR <= 20%) | **not met** on either split |

## Totals

| split | Recall | FDR | FPR | failed cases |
|---|---|---|---|---|
| dev | 43.28% [35.20, 51.74] (58/134) | 74.22% [68.13, 79.50] (167/225) | 8.53% [4.83, 14.62] (11/129) | 0 |
| holdout | 30.56% [22.66, 39.79] (33/108) | 78.71% [71.61, 84.42] (122/155) | 5.61% [2.60, 11.70] (6/107) | 0 |

Intervals are 95% Wilson intervals. Definitions are in
`src/kagami/analysis/corpus.h`. Per checker there are only 3 to 8 expected
defects in a split, so per-checker intervals are very wide.

FPR is low while FDR is high because FPR only asks whether a checker fired on
its own negative cases. Most false reports come from a checker firing on cases
written for another checker.

### Effect of the label changes and of the engine

The T-78 baseline (`7bfbc0b`) was measured on an older engine, so the current
engine was also run on the old labels (`78155e4`).

| split | engine | labels | Recall | FDR | FPR |
|---|---|---|---|---|---|
| dev | `7bfbc0b` | old | 32.33% (43/133) | 78.61% (158/201) | 6.98% (9/129) |
| dev | `d78d3bf` | old | 42.11% (56/133) | 75.22% (170/226) | 8.53% (11/129) |
| dev | `d78d3bf` | reviewed | 43.28% (58/134) | 74.22% (167/225) | 8.53% (11/129) |
| holdout | `7bfbc0b` | old | 25.47% (27/106) | 81.63% (120/147) | 6.54% (7/107) |
| holdout | `d78d3bf` | old | 31.13% (33/106) | 78.85% (123/156) | 5.61% (6/107) |
| holdout | `d78d3bf` | reviewed | 30.56% (33/108) | 78.71% (122/155) | 5.61% (6/107) |

Most of the movement since T-78 comes from the engine, not from the labels.

## Second pass (T-78a)

A second reviewer judged all 472 cases from shuffled copies with neutral names,
comments removed and the `.expected` files withheld. The verdicts were committed
(`9a78e7e`, [corpus-eval-review.csv](corpus-eval-review.csv)) before any label
was opened, and the label changes (`267fc21`) before `kagami` was run.

| agreement with the original labels | cases |
|---|---|
| same set of expected defects (checker and overlapping line) | 461 / 472 (97.7%) |
| of which also the same alternative and `allow` lines | 393 |
| same defects, different alternative or `allow` lines | 68 |
| different set of expected defects | 11 |

The 11 differences:

| kind | cases | outcome |
|---|---|---|
| same fault, different primary checker (BUF-001/BUF-003 3, LOG-002/NUL-006 2, NUL-005/UNINIT-002 or -003 2, UNINIT-002/-003 1) | 8 | original kept; `review-note` added; NUL-006 allowed in the 2 LOG-002 cases |
| defect missing from the labels (constant NULL test in 2 NUL-005 negatives; write-only static local that was only `allow`) | 3 | added |

No defect was removed and no defect line was judged wrong. 32 sidecars had label
lines changed (alternative lines, `allow` lines, or the 3 added defects), and one
source was edited: `int001_n_accumulate_loop.c` had an unreachable final
`return`. All 472 sidecars now name the reviewer.

Conventions settled:

- OFF_BY_ONE also accepts the line with the wrong boundary expression (loop
  condition, guard, short allocation).
- `return p;` after `free(p)` is USE_AFTER_FREE.
- A RAII guard object counts as used.
- A write-only static local is UNUSED_VARIABLE.

## Known limits

- **No human has reviewed any label.** The author and the reviewer are both AI
  models of the same family (the sidecars record Claude Sonnet 5.6 for both), so
  shared misunderstandings would not show up as disagreements. The 97.7%
  agreement is not evidence of correctness to that degree.
- The second pass was not perfectly blind: the reviewer saw the names of a few
  BUF-001 cases in a directory listing, knew the case name behind one open
  question (`log005_p_swap_typo`), and identifiers in the sources can hint at
  the intent.
- The cases are small single files. Real projects will behave differently.
- The only include is `stddef.h`, so system-header noise is hardly measured.
- Scoring is by line. A defensible report on a line that is not listed still
  counts as a miss plus a false report.
- Do not tune checkers against the holdout split.

## dev

```
corpus: expected=134 detected=58 missed=76 false_positives=167 reported=225 detection_rate=43.28% fdr=74.22% fpr=8.53% cases=259 failed=0
```

| checker | pos | neg | TP | FN | FP | TN | Recall [95% CI] | FDR [95% CI] | FPR [95% CI] |
|---|---|---|---|---|---|---|---|---|---|
| KGM-BUF-001 | 6 | 6 | 3 | 3 | 0 | 6 | 50.00% [18.76, 81.24] (3/6) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 39.03] (0/6) |
| KGM-BUF-002 | 5 | 5 | 2 | 3 | 0 | 5 | 40.00% [11.76, 76.93] (2/5) | 0.00% [0.00, 65.76] (0/2) | 0.00% [0.00, 43.45] (0/5) |
| KGM-BUF-003 | 5 | 5 | 1 | 4 | 1 | 4 | 20.00% [3.62, 62.45] (1/5) | 50.00% [9.45, 90.55] (1/2) | 20.00% [3.62, 62.45] (1/5) |
| KGM-INT-001 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-002 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-INT-003 | 5 | 5 | 3 | 2 | 1 | 4 | 60.00% [23.07, 88.24] (3/5) | 25.00% [4.56, 69.94] (1/4) | 20.00% [3.62, 62.45] (1/5) |
| KGM-INT-005 | 5 | 5 | 2 | 3 | 0 | 5 | 40.00% [11.76, 76.93] (2/5) | 0.00% [0.00, 65.76] (0/2) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-001 | 6 | 6 | 4 | 2 | 0 | 6 | 66.67% [30.00, 90.32] (4/6) | 0.00% [0.00, 48.99] (0/4) | 0.00% [0.00, 39.03] (0/6) |
| KGM-LOG-002 | 5 | 5 | 2 | 3 | 23 | 5 | 40.00% [11.76, 76.93] (2/5) | 92.00% [75.03, 97.78] (23/25) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-005 | 6 | 6 | 2 | 4 | 0 | 6 | 33.33% [9.68, 70.00] (2/6) | 0.00% [0.00, 65.76] (0/2) | 0.00% [0.00, 39.03] (0/6) |
| KGM-MEM-001 | 7 | 7 | 4 | 4 | 8 | 6 | 50.00% [21.52, 78.48] (4/8) | 66.67% [39.06, 86.19] (8/12) | 14.29% [2.57, 51.31] (1/7) |
| KGM-MEM-002 | 4 | 4 | 1 | 3 | 1 | 3 | 25.00% [4.56, 69.94] (1/4) | 50.00% [9.45, 90.55] (1/2) | 25.00% [4.56, 69.94] (1/4) |
| KGM-MEM-003 | 6 | 6 | 0 | 6 | 0 | 6 | 0.00% [0.00, 39.03] (0/6) | N/A | 0.00% [0.00, 39.03] (0/6) |
| KGM-MEM-004 | 5 | 5 | 3 | 2 | 3 | 4 | 60.00% [23.07, 88.24] (3/5) | 50.00% [18.76, 81.24] (3/6) | 20.00% [3.62, 62.45] (1/5) |
| KGM-NUL-001 | 6 | 5 | 0 | 6 | 0 | 5 | 0.00% [0.00, 39.03] (0/6) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-002 | 5 | 5 | 0 | 5 | 17 | 4 | 0.00% [0.00, 43.45] (0/5) | 100.00% [81.57, 100.00] (17/17) | 20.00% [3.62, 62.45] (1/5) |
| KGM-NUL-003 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-004 | 4 | 4 | 2 | 2 | 56 | 4 | 50.00% [15.00, 85.00] (2/4) | 96.55% [88.27, 99.05] (56/58) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-005 | 4 | 4 | 3 | 1 | 1 | 3 | 75.00% [30.06, 95.44] (3/4) | 25.00% [4.56, 69.94] (1/4) | 25.00% [4.56, 69.94] (1/4) |
| KGM-NUL-006 | 4 | 4 | 3 | 1 | 25 | 3 | 75.00% [30.06, 95.44] (3/4) | 89.29% [72.80, 96.29] (25/28) | 25.00% [4.56, 69.94] (1/4) |
| KGM-STY-001 | 6 | 6 | 7 | 0 | 1 | 5 | 100.00% [64.57, 100.00] (7/7) | 12.50% [2.24, 47.09] (1/8) | 16.67% [3.01, 56.35] (1/6) |
| KGM-STY-003 | 5 | 5 | 7 | 0 | 0 | 5 | 100.00% [64.57, 100.00] (7/7) | 0.00% [0.00, 35.43] (0/7) | 0.00% [0.00, 43.45] (0/5) |
| KGM-UNINIT-001 | 6 | 6 | 2 | 4 | 13 | 5 | 33.33% [9.68, 70.00] (2/6) | 86.67% [62.12, 96.26] (13/15) | 16.67% [3.01, 56.35] (1/6) |
| KGM-UNINIT-002 | 5 | 5 | 4 | 1 | 8 | 5 | 80.00% [37.55, 96.38] (4/5) | 66.67% [39.06, 86.19] (8/12) | 0.00% [0.00, 43.45] (0/5) |
| KGM-UNINIT-003 | 5 | 5 | 3 | 2 | 9 | 4 | 60.00% [23.07, 88.24] (3/5) | 75.00% [46.77, 91.11] (9/12) | 20.00% [3.62, 62.45] (1/5) |
| total | 130 | 129 | 58 | 76 | 167 | 118 | 43.28% [35.20, 51.74] (58/134) | 74.22% [68.13, 79.50] (167/225) | 8.53% [4.83, 14.62] (11/129) |

## holdout

```
corpus: expected=108 detected=33 missed=75 false_positives=122 reported=155 detection_rate=30.56% fdr=78.71% fpr=5.61% cases=213 failed=0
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
| KGM-LOG-002 | 5 | 5 | 2 | 3 | 22 | 5 | 40.00% [11.76, 76.93] (2/5) | 91.67% [74.15, 97.68] (22/24) | 0.00% [0.00, 43.45] (0/5) |
| KGM-LOG-005 | 4 | 4 | 3 | 1 | 0 | 4 | 75.00% [30.06, 95.44] (3/4) | 0.00% [0.00, 56.15] (0/3) | 0.00% [0.00, 48.99] (0/4) |
| KGM-MEM-001 | 5 | 5 | 0 | 5 | 5 | 5 | 0.00% [0.00, 43.45] (0/5) | 100.00% [56.55, 100.00] (5/5) | 0.00% [0.00, 43.45] (0/5) |
| KGM-MEM-002 | 4 | 4 | 1 | 3 | 0 | 4 | 25.00% [4.56, 69.94] (1/4) | 0.00% [0.00, 79.35] (0/1) | 0.00% [0.00, 48.99] (0/4) |
| KGM-MEM-003 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-MEM-004 | 5 | 5 | 0 | 5 | 0 | 5 | 0.00% [0.00, 43.45] (0/5) | N/A | 0.00% [0.00, 43.45] (0/5) |
| KGM-NUL-001 | 3 | 4 | 0 | 3 | 1 | 4 | 0.00% [0.00, 56.15] (0/3) | 100.00% [20.65, 100.00] (1/1) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-002 | 5 | 5 | 0 | 5 | 21 | 3 | 0.00% [0.00, 43.45] (0/5) | 100.00% [84.54, 100.00] (21/21) | 40.00% [11.76, 76.93] (2/5) |
| KGM-NUL-003 | 4 | 4 | 0 | 4 | 0 | 4 | 0.00% [0.00, 48.99] (0/4) | N/A | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-004 | 4 | 4 | 1 | 3 | 15 | 4 | 25.00% [4.56, 69.94] (1/4) | 93.75% [71.67, 98.89] (15/16) | 0.00% [0.00, 48.99] (0/4) |
| KGM-NUL-005 | 4 | 4 | 2 | 2 | 1 | 3 | 50.00% [15.00, 85.00] (2/4) | 33.33% [6.15, 79.23] (1/3) | 25.00% [4.56, 69.94] (1/4) |
| KGM-NUL-006 | 4 | 4 | 2 | 4 | 22 | 4 | 33.33% [9.68, 70.00] (2/6) | 91.67% [74.15, 97.68] (22/24) | 0.00% [0.00, 48.99] (0/4) |
| KGM-STY-001 | 5 | 5 | 5 | 0 | 3 | 5 | 100.00% [56.55, 100.00] (5/5) | 37.50% [13.68, 69.43] (3/8) | 0.00% [0.00, 43.45] (0/5) |
| KGM-STY-003 | 5 | 5 | 5 | 0 | 5 | 4 | 100.00% [56.55, 100.00] (5/5) | 50.00% [23.66, 76.34] (5/10) | 20.00% [3.62, 62.45] (1/5) |
| KGM-UNINIT-001 | 4 | 4 | 1 | 3 | 9 | 4 | 25.00% [4.56, 69.94] (1/4) | 90.00% [59.58, 98.21] (9/10) | 0.00% [0.00, 48.99] (0/4) |
| KGM-UNINIT-002 | 4 | 4 | 2 | 2 | 6 | 4 | 50.00% [15.00, 85.00] (2/4) | 75.00% [40.93, 92.85] (6/8) | 0.00% [0.00, 48.99] (0/4) |
| KGM-UNINIT-003 | 3 | 3 | 2 | 1 | 8 | 2 | 66.67% [20.77, 93.85] (2/3) | 80.00% [49.02, 94.33] (8/10) | 33.33% [6.15, 79.23] (1/3) |
| total | 106 | 107 | 33 | 75 | 122 | 101 | 30.56% [22.66, 39.79] (33/108) | 78.71% [71.61, 84.42] (122/155) | 5.61% [2.60, 11.70] (6/107) |
