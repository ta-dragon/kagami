# External benchmarks (E14)

How KAGAMI is measured on public suites it was not written for. Status of the
tasks is in [0003](0003-phase1-task-breakdown.md).

## Suites

| suite | version | truth | reader |
|---|---|---|---|
| Juliet C/C++ | 1.3.1, SARD 116 | CWE per case; `bad` and `good*` functions | `juliet` |
| SATE6 Wireshark / SQLite | SARD 119 / 118 | file and line per case | T-85 |
| CASTLE C250 | 1.1 | CWE and lines; 100 clean programs | `castle` |
| SV-COMP | tag `svcomp26` | verdict per property and program | T-86 |
| SecVulEval, LLM4Security | 2025 / 2026 | function, statement or line in real projects | `secvuleval`, `llm4security`; see [bench/realworld.md](bench/realworld.md) |

The suites are third-party files and are not committed.

## Method

`tools/bench/kbench.py` (Linux, Python standard library) has three steps:

```bash
python3 tools/bench/kbench.py prepare castle --root ~/kagami-bench/castle
python3 tools/bench/kbench.py run --root ~/kagami-bench/castle --kagami <release build>/bin/kagami --out ~/kagami-bench/out/castle
python3 tools/bench/kbench.py score --root ~/kagami-bench/castle --out ~/kagami-bench/out/castle --list 50
```

- **recall**: cases with a defect in which a report of the right CWE family is on the defect.
- **near**: right family, but on a line the suite does not name.
- **clean hit**: clean programs (Juliet: cases, for their `good*` functions) with a report of the case's family.
- **FDR**: wrong reports / judged reports.
- **other**: reports of another family. The suites do not say whether these are right.
- Real projects (`function` match): a report inside the function that was fixed. One
  the fixed function has too does not count. **recall** is the strict variant (within
  2 lines of a changed line), **near** is elsewhere in the function.

## Rules against tuning to the suites

1. Cases are split in half by a hash. The flow variants of one Juliet mistake stay in one half.
2. While the analyser is being improved, only the tune half is looked at. The
   holdout half may be scored, but its cases are neither listed nor read.
3. No checker may use names or comments of a suite (`bad`, `good`, `CWE...`, `POTENTIAL FLAW`).
4. A gain that raises wrong reports on the clean programs or on cJSON/zlib is not a gain.

## Working on a detection task

- Loop: score the tune half, group the missed cases by cause, fix the cause that
  is general and frequent, test, score again. Think "what would a reviewer of real
  code want reported", not "what does this suite contain".
- `tools/bench/dev.sh <checkout> <name> [build] [test] [bench] [real]` (Linux)
  builds a checkout, runs the tests, scores CASTLE and a Juliet sample, and counts
  the reports on cJSON and zlib. `kbench.py score --list N --filter CWE416` lists
  missed cases and wrong reports of the tune half; `run --filter CWE416 --split tune`
  analyses only those.
- Benchmark runs of all checkouts share one lock and use `BENCH_JOBS` (10) each, so
  they queue instead of slowing each other down. The default Juliet sample is 4,000
  cases; use `SAMPLE=12000` once, for the final before/after numbers. Results of the
  same sources are reused, so the baseline needs no run of its own.
- Tests go to `tests/bench/t<task>_test.cpp`, with self-written code: for every new
  detection one test that it is reported and one that the corrected code is silent.
- CI checks the format: run `clang-format -i` (23.1, `C:\Program Files\LLVM\bin`) on
  the changed C++ files before a commit.
- Everything of the acceptance values stays: all existing tests, the seed corpus at
  100% / 0%, the evaluation corpus not worse.
- A checker must name what it knows. If the evidence is only "could be", it is not
  reported at integrity 3 or above.
- Ids, names and CWEs of checkers come from [03-checkers](../spec/03-checkers.md);
  a checker missing there is added to that table.

## Baseline (2026-12-30, commit `be74df3`)

| suite | tune recall | tune clean hit | holdout recall | holdout clean hit |
|---|---|---|---|---|
| CASTLE C250 | 12.5% (8/64) | 0.0% (0/43) | 12.8% (11/86) | 1.8% (1/57) |
| Juliet, 12,000 of 64,098 cases | 8.5% (496/5843) | 1.8% (105/5843) | 7.3% (447/6157) | 1.5% (95/6157) |
| SecVulEval, 805 functions (`65b4fd8`) | 1.3% (5/387) | 3.9% (15/387) | 0.0% (0/418) | 1.2% (5/418) |
| LLM4Security, 29 functions (`65b4fd8`) | 5.6% (1/18) | 0.0% (0/18) | 9.1% (1/11) | 0.0% (0/11) |
| SV-COMP 2026, 2,000 of 8,123 cases per half ([details](bench/svcomp.md)) | 6.6% (40/604) | 4.2% (59/1396) | 14.6% (78/533) | 5.7% (83/1467) |

The denominators hold all CWEs of the suites, also those without a checker.
cJSON: 1 report; zlib: 127 (57 UNUSED_FUNCTION, 35 UNUSED_VARIABLE, 28 DEAD_CODE,
7 NULL_RETURNS).

## Progress

Juliet: a sample of 4,000 cases, not the 12,000 of the baseline.

| merged | CASTLE tune / holdout | clean hit | Juliet tune / holdout | clean hit | SecVulEval tune | clean hit |
|---|---|---|---|---|---|---|
| T-90, T-92, T-93, T-94 | 39.1% / 36.0% | 0/43, 2/57 | 27.1% / 24.8% | 2.5% / 2.6% | 1.8% (7/387) | 4.1% (16/387) |
| + T-88 | 51.6% / 45.3% | 0/43, 1/57 | 31.9% / 29.5% | 1.8% / 1.9% | 2.1% (8/387) | 4.1% (16/387) |
| + T-91 | 65.6% / 57.0% | 0/43, 5/57 | 54.0% / 51.8% | 1.6% / 2.4% | 2.1% (8/387) | 4.4% (17/387) |
| + T-97a | 65.6% / 57.0% | 0/43, 5/57 | 54.2% / 51.8% | 1.6% / 2.4% | 1.6% (6/387) | 3.1% (12/387) |
| + T-89 | 65.6% / 57.0% | 0/43, 5/57 | 74.0% / 69.2% | 1.6% / 2.5% | 1.6% (6/387) | 3.1% (12/387) |
| + T-97b | 65.6% / 57.0% | 0/43, 5/57 | 74.3% / 70.2% | 1.6% / 2.6% | 1.6% (6/387) | 3.1% (12/387) |
| + T-99, T-97c | 65.6% / 55.8% | 0/43, 2/57 | 74.3% / 70.2% | 1.6% / 2.6% | 1.6% (6/387) | 3.1% (12/387) |
| + T-95 | 65.6% / 55.8% | 0/43, 2/57 | 74.3% / 70.2% | 1.6% / 2.6% | 1.6% (6/387) | 3.1% (12/387) |
| + T-96 | 65.6% / 55.8% | 0/43, 2/57 | 74.4% / 70.3% | 1.6% / 2.6% | 2.3% (9/387) | 3.4% (13/387) |
| + T-100 ([details](bench/juliet.md)) | 65.6% / 55.8% | 0/43, 2/57 | 84.7% / 80.4% | 1.6% / 2.7% | 2.3% (9/387) | 3.4% (13/387) |

A sample of T-93's reports on SecVulEval tune code was mostly right (overlapping
`strcpy`, `%d` for a `long`, `sscanf` results dropped). Ignored
`pthread_mutex_lock` results made up a large part of it and are no longer reported.
