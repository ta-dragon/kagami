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
- The steps `sec` and `sv` of `dev.sh` score the tune halves of SecVulEval and the
  SV-COMP sample. `show_misses.py` shows missed real cases with the diff of their fix.
- Benchmark runs of all checkouts share one lock and use `BENCH_JOBS` (12) each, so
  they queue instead of slowing each other down. Results of the same sources are
  reused for every suite and need no lock.
- **Who measures what** (waiting for benchmarks was most of the time of T-101 to
  T-105): the coordinator scores the baseline once before the tasks start, so
  `dev.sh` on an unchanged checkout answers at once. A task runs only the suite it is
  about (`sec` for real code), after a change that can move it, and the unit tests. The
  coordinator runs all suites and all tests on Windows and Linux once per merge.
  `SAMPLE=12000` is for the record after a round, not for a task.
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
| the same, new Juliet case list | | | 86.7% / 81.8% | 1.6% / 2.7% | | |
| + T-105 ([details](bench/svcomp.md)) | 65.6% / 55.8% | 0/43, 2/57 | 86.7% / 81.8% | 1.3% / 2.3% | 2.3% (9/387) | 3.4% (13/387) |
| + T-101 | 65.6% / 55.8% | 0/43, 2/57 | 86.7% / 81.8% | 1.3% / 2.3% | 3.1% (12/387) | 3.6% (14/387) |
| + T-102 | 65.6% / 55.8% | 0/43, 2/57 | 86.7% / 81.8% | 1.3% / 2.3% | 4.7% (18/387) | 3.6% (14/387) |
| + T-103, T-104 | 65.6% / 55.8% | 0/43, 2/57 | 86.7% / 81.8% | 1.3% / 2.3% | 5.4% (21/387) | 3.9% (15/387) |
| + T-108, T-109, T-110, T-111 (see below) | 65.6% / 55.8% | 0/43, 1/57 | 86.7% / 82.0% | 1.3% / 2.3% | 7.2% (28/387) | 4.9% (19/387) |
| + T-107 | 65.6% / 55.8% | 0/43, 1/57 | 86.7% / 82.0% | 1.3% / 2.3% | 7.8% (30/387) | 5.2% (20/387) |

A sample of T-93's reports on SecVulEval tune code was mostly right (overlapping
`strcpy`, `%d` for a `long`, `sscanf` results dropped). Ignored
`pthread_mutex_lock` results made up a large part of it and are no longer reported.

## All suites after the second round (T-101 to T-105, 2027-01-03, commit `ca7d036`)

Against T-98. Same cases and sizes.

| suite | tune recall | tune clean hit | holdout recall | holdout clean hit |
|---|---|---|---|---|
| CASTLE C250 | 65.6% (42/64), same | 0/43, same | 55.8% (48/86), same | 2/57, same |
| Juliet, 12,000 cases | 87.1% (5088/5843), same | 92 -> 76/5843 | 83.4% (5137/6157), same | 157 -> 126/6157 |
| SecVulEval | 9 -> 21/387 (5.4%) | 13 -> 15/387 | **7 -> 7/418** (1.7%) | 5 -> 6/418 |
| LLM4Security | 2/18, same | 0 -> 1/18 | 1/11, same | 0/11, same |
| SV-COMP 2026, 2,000 cases per half | 62 -> 61/604 | 81 -> 64/1396 | 108 -> 107/533 | 102 -> 91/1467 |
| SATE6 Wireshark | 10/42, same | 0/42, same | 1/33, same | 0/33, same |
| SATE6 SQLite | 1/13, same | no fixed tree | 3/17, same | no fixed tree |

- **The gain on real vulnerabilities did not generalise.** Twelve more finds on the
  half the rules were written from, none on the other. T-101 to T-104 each started
  from a few missed cases, and their rules describe those cases. They are kept,
  because they add few wrong reports, but the tune value of SecVulEval is no longer
  an estimate of anything.
- The fewer wrong reports of T-105 did carry over to the holdout halves.

Consequence for the next round (T-106): split the tune half again by project. Rules
are written from one part and count only if they also find cases in the other.
Causes are counted by what the engine did in the function (not reached, step limit,
size unknown, value unknown), not by reading a few cases.

## Why real vulnerabilities are missed (T-106, 2027-01-03)

The tune half of SecVulEval is split by project (`kbench.part_of`): "make" (208 cases, 13
found) is read and worked on, "check" (179 cases, 8 found) is only counted. All 195 missed
cases of "make" were read by four agents, with small programs to find what silences the
engine. By their judgement 95 of them show in the file to an analyser with more general
abilities; the others rest on a caller's contract, another file, or a change that fixes
nothing in that function. What is missing most, and the task for it:

| missing ability | task |
|---|---|
| functions of the program that read input are not known as sources; input offsets are lost in pointer arithmetic | T-107 |
| rules about the order of check and use exist but give up too early | T-108 |
| the size of a buffer held in a member, and sizes known only as a symbol | T-109 |
| findings in branchy callees are dropped, aliases are lost in loops | T-110 |
| null arguments of `memcpy`, untested results kept in members, own allocators | T-111 |

`analyze --engine-log` writes per line what the path engine knew, and `miss_causes.py`
counts it for the missed cases. About half of the missed functions are cut short by a limit,
but **that is not why they are missed**: with ten times the limits (steps, states, forks,
inlined steps) nothing more was found, 2 more clean cases were hit, and the run took 226 s
instead of about 75 s. The limits stay as they are.

What the log shows at the lines of the 366 missed cases (both parts), or later in the function:

| kind of defect | missed | what the engine did not know |
|---|---:|---|
| buffer | 255 | the size of the buffer 115, the position 33; 54 had no memory event near the line |
| null pointer | 41 | whether the pointer may be null 23; 12 were taken to be not null |
| release | 28 | 14 had no release near the line |
| integer | 26 | where the value comes from: 25 (1 was known to be input) |

## Causes worked on (T-107 to T-111, 2027-01-03)

SecVulEval tune, the merged branch. Rules come from the cases of "make"; "check"
was only counted.

| | found, make | found, check | clean hit, make / check | reports |
|---|---|---|---|---|
| after T-106 | 13/208 | 8/179 | 13 / 2 | 7447 |
| + T-108, T-109, T-110, T-111 | 19/208 | 9/179 | 16 / 3 | 7758 |
| + T-107 | 21/208 | 9/179 | 17 / 3 | 7975 |

Most of the gain is in "make", so it is mostly not general. Taken out at the
merges, each without a find: `s[strlen(s) - 1]` of a string tested elsewhere (it
reported correct code) and leaks of blocks from allocators known by name only
(four of ten wrong). Fixed at the merges: stale values of `a[id].n`, and a
callback reported although the caller of the function tests it. T-107 took bytes
the program had put into its own buffer for input, and `*(unsigned char *)&word`
for the whole number (two false reports on zlib).

The share of wrong reports in "make" rose from 53.3% to 61.0% with T-107.

## All suites after the first round (T-98, 2027-01-02, commit `a3863ba`)

Same sizes as the baseline. Juliet uses the new case list (T-100), in which cases
written for Windows are analysed for a Windows target.

| suite | tune recall | tune clean hit | holdout recall | holdout clean hit |
|---|---|---|---|---|
| CASTLE C250 | 12.5% -> 65.6% (42/64) | 0/43 -> 0/43 | 12.8% -> 55.8% (48/86) | 1/57 -> 2/57 |
| Juliet, 12,000 cases | 8.5% -> 87.1% (5088/5843) | 1.8% -> 1.6% (92/5843) | 7.3% -> 83.4% (5137/6157) | 1.5% -> 2.5% (157/6157) |
| SecVulEval | 1.3% -> 2.3% (9/387) | 3.9% -> 3.4% (13/387) | 0.0% -> 1.7% (7/418) | 1.2% -> 1.2% (5/418) |
| LLM4Security | 5.6% -> 11.1% (2/18) | 0/18 -> 0/18 | 9.1% -> 9.1% (1/11) | 0/11 -> 0/11 |
| SV-COMP 2026, 2,000 cases per half | 6.6% -> 10.3% (62/604) | 4.2% -> 5.8% (81/1396) | 14.6% -> 20.3% (108/533) | 5.7% -> 7.0% (102/1467) |
| the same without `NULL_RETURNS` | 4.6% -> 8.9% (54/604) | 1.5% -> 3.1% (43/1396) | 11.6% -> 18.4% (98/533) | 1.8% -> 3.4% (50/1467) |
| SATE6 Wireshark | 16.7% -> 23.8% (10/42) | 0/42 -> 0/42 | 3.0% -> 3.0% (1/33) | 0/33 -> 0/33 |
| SATE6 SQLite | 7.7% -> 7.7% (1/13) | no fixed tree | 17.6% -> 17.6% (3/17) | no fixed tree |

What got worse: clean hits on the Juliet holdout half and on both halves of SV-COMP.
SQLite is now read as one unit, which it is meant to be (`prepare sate6_sqlite` builds
`all.c`): no case parses only in part any more, before it was 21 of 30.

The gain on synthetic programs did not carry over to real vulnerabilities.

### SecVulEval misses, tune half

Of the 387 cases, about 70% are out-of-bounds reads and writes (CWE-125: 124,
787: 60, 119: 67, 122: 11, 120: 7). The fixes of 54 missed cases, drawn at random,
were read and given one cause each. The judgement is by one reader from the diff,
so the shares are rough.

| cause | of 54 | example | task |
|---|---:|---|---|
| a parser reads before, past or without the check of the end of its buffer | 11 | tcpdump `isakmp_rfc3948_print`, radare2 `get_debug_info` | T-101 |
| index `n - 1` with `n` possibly 0, or tested only after the access | 3 | tcpdump `get_next_file`, vim `yank_copy_line` | T-102 |
| a range check that is always true or that overflows itself | 2 | file `do_bid_note`, krb5 `krb5_pac_parse` | T-102 |
| a fixed array or table indexed up to a field or a byte from the input | 4 | LibRaw `identify_process_dng_fields`, FreeRDP `update_prepare_order_info` | T-103 |
| release through a wrapper, a library function that returns null, a list walked past its end, a buffer one element short | 5 | gpac `gf_odf_vvc_cfg_read_bs`, mruby `mrb_class_real` | T-104 |
| nothing wrong in the function: state, protocol or a caller's contract; or the change does not show the defect | 29 | mruby `mrb_remove_method`, mujs `cstm` | none |

So about half of the misses are out of reach for an analyser that looks for
mistakes in the code of a function and its callees, and recall on this suite
cannot come near that of Juliet. The first two rows are the largest and the most
local.
